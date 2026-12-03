param([string]$Exe,[string]$Out,[string]$Image,[string]$MenuList,[switch]$ProbeSave,[string]$OnlyGroup,[string]$OnlyItem,[string]$StartAt)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class AuditWindows {
 [StructLayout(LayoutKind.Sequential)] public struct Point {public int X,Y;}
 [DllImport("user32")] static extern bool ScreenToClient(IntPtr w,ref Point p);
 [DllImport("user32")] static extern bool PostMessage(IntPtr w,int m,IntPtr a,IntPtr b);
 [DllImport("user32",CharSet=CharSet.Unicode)] static extern IntPtr SendMessage(IntPtr w,int m,IntPtr a,string text);
 [DllImport("user32")] static extern IntPtr GetDlgItem(IntPtr w,int id);
 [DllImport("user32")] static extern bool EnumChildWindows(IntPtr w,Each callback,IntPtr tag);
 [DllImport("user32",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr w,System.Text.StringBuilder b,int n);
 public delegate bool Each(IntPtr w,IntPtr tag);
 [DllImport("user32")] static extern bool EnumWindows(Each callback,IntPtr tag);
 [DllImport("user32")] static extern bool IsWindowVisible(IntPtr w);
 [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr w,out int pid);
 [DllImport("user32")] public static extern bool SetProcessDPIAware();
 public static IntPtr[] Windows(int owner){
  var result=new List<IntPtr>();
  EnumWindows((h,l)=>{int p;GetWindowThreadProcessId(h,out p);if(p==owner&&IsWindowVisible(h))result.Add(h);return true;},IntPtr.Zero);
  return result.ToArray();
 }
 public static void Mouse(IntPtr h,int x,int y,bool click){
  var p=new Point{X=x,Y=y}; ScreenToClient(h,ref p);var l=new IntPtr((p.Y<<16)|(p.X&65535));
  PostMessage(h,0x200,IntPtr.Zero,l);
  if(click){PostMessage(h,0x201,new IntPtr(1),l);PostMessage(h,0x202,IntPtr.Zero,l);}
 }
 public static void Escape(IntPtr h){PostMessage(h,0x100,new IntPtr(27),IntPtr.Zero);PostMessage(h,0x101,new IntPtr(27),IntPtr.Zero);}
 public static bool FileName(IntPtr h,string file){
  var ok=GetDlgItem(h,1);if(ok==IntPtr.Zero)return false;IntPtr edit=IntPtr.Zero;
  EnumChildWindows(h,(c,t)=>{var b=new System.Text.StringBuilder(80);GetClassName(c,b,80);
    if(b.ToString()=="Edit"&&IsWindowVisible(c)){edit=c;return false;}return true;},IntPtr.Zero);
  if(edit==IntPtr.Zero)return false;SendMessage(edit,12,IntPtr.Zero,file);PostMessage(h,273,new IntPtr(1),ok);return true;
 }
 public static void Close(IntPtr h){PostMessage(h,16,IntPtr.Zero,IntPtr.Zero);}
}
"@
[void][AuditWindows]::SetProcessDPIAware()
$proc=Start-Process -FilePath $Exe -WorkingDirectory (Split-Path $Exe) -PassThru -WindowStyle Hidden
$rows=New-Object System.Collections.ArrayList
function nodes($h){
 try{
  $r=[System.Windows.Automation.AutomationElement]::FromHandle($h)
  if($r){$r.FindAll([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.Condition]::TrueCondition)}
 }catch [System.Management.Automation.MethodInvocationException]{return}
}
function click($handle,$node,[bool]$press){
 $b=$node.Current.BoundingRectangle
 [AuditWindows]::Mouse($handle,[int]($b.Left+$b.Width/2),[int]($b.Top+$b.Height/2),$press)
}
function inspectPopup($handle,$path,[int]$depth){
 $items=@(nodes $handle | Where-Object {$_.Current.ControlType.ProgrammaticName -eq 'ControlType.MenuItem' -and $_.Current.Name -and -not $_.Current.IsOffscreen})
 foreach($item in $items){
  $name=$item.Current.Name
  [void]$rows.Add(@{path=$path;name=$name;enabled=$item.Current.IsEnabled})
  if($depth -gt 2 -or -not $item.Current.IsEnabled){continue}
  $before=@([AuditWindows]::Windows($proc.Id));click $handle $item $false;Start-Sleep -Milliseconds 270
  foreach($sub in [AuditWindows]::Windows($proc.Id)){
   if($before -notcontains $sub){inspectPopup $sub ($path+'/'+$name) ($depth+1);[AuditWindows]::Escape($sub);Start-Sleep -Milliseconds 80}
  }
 }
}
function openItem($category,$title){
 $head=$menus | Where-Object {$_.Current.Name -eq $category} | Select-Object -First 1
 if(!$head){return $false}
 for($try=0;$try -lt 3;$try++){
  click $main $head $true;Start-Sleep -Milliseconds 240
  foreach($hwnd in [AuditWindows]::Windows($proc.Id)){
   if($hwnd -eq $main){continue}
   $match=nodes $hwnd | Where-Object {$_.Current.ControlType.ProgrammaticName -eq 'ControlType.MenuItem' -and $_.Current.Name.Trim() -eq $title.Trim()} | Select-Object -First 1
   if($match -and $match.Current.IsEnabled){click $hwnd $match $true;return $true}
  }
 }
 return $false
}
function getFields($handle){
 foreach($el in (nodes $handle)){
  $typ=$el.Current.ControlType.ProgrammaticName.Replace('ControlType.','');$label=$el.Current.Name
  if($el.Current.IsOffscreen -or $typ -notin 'Text','Edit','Spinner','Slider','RadioButton','CheckBox','ComboBox','Button','Group','TabItem'){continue}
  $r=@{type=$typ;name=$label}
  $range=$null;$value=$null
  if($el.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern,[ref]$range)){
    $r['min']=$range.Current.Minimum;$r['max']=$range.Current.Maximum;$r['value']=$range.Current.Value
  }elseif($el.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern,[ref]$value)){$r['value']=$value.Current.Value}
  if($label -or $r.ContainsKey('value')){$r}
 }
}
try{
 Start-Sleep -Seconds 5;$proc.Refresh();$main=$proc.MainWindowHandle
 $menus=@(nodes $main | Where-Object {$_.Current.ControlType.ProgrammaticName -eq 'ControlType.MenuItem' -and -not $_.Current.IsOffscreen})
 if($Image){
  $items=Get-Content $MenuList -Raw -Encoding UTF8 | ConvertFrom-Json
  $open=$items | Where-Object {$_.path -eq 'Files' -and $_.name -match 'Open +File or Video'} | Select-Object -First 1
  if(!(openItem 'Files' $open.name)){throw "Cannot open source menu"}
  $filled=$false
  for($i=0;$i -lt 40 -and !$filled;$i++){
   Start-Sleep -Milliseconds 150
   foreach($handle in [AuditWindows]::Windows($proc.Id)){if($handle -ne $main -and [AuditWindows]::FileName($handle,$Image)){$filled=$true;break}}
  }
  if(!$filled){throw "No native image chooser"}
  Start-Sleep -Seconds 1
  $baseline=@([AuditWindows]::Windows($proc.Id))
  if($ProbeSave){
   $entry=$items | Where-Object {$_.path -eq 'IMAGE TOOLS' -and $_.name -like '*Local Contrast*'} | Select-Object -First 1
   if(!(openItem $entry.path $entry.name)){throw "Cannot open local contrast"}
   Start-Sleep -Milliseconds 700
   foreach($hw in [AuditWindows]::Windows($proc.Id)){
    if($baseline -contains $hw){continue}
    foreach($el in (nodes $hw)){
     if($el.Current.ControlType.ProgrammaticName -eq 'ControlType.Spinner'){
      $el.GetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern).SetValue(4)
     }
     if($el.Current.ControlType.ProgrammaticName -eq 'ControlType.Button' -and $el.Current.Name -eq 'OK'){
      click $hw $el $true;break
     }
    }
   }
   Start-Sleep -Seconds 1
   $save=$items | Where-Object {$_.path -eq 'Files' -and $_.name -like 'Save As*'} | Select-Object -First 1
   if(!(openItem 'Files' $save.name)){throw "Cannot open Save As"}
   Start-Sleep -Milliseconds 600
   foreach($hw in [AuditWindows]::Windows($proc.Id)){if($baseline -notcontains $hw){
    $window=[System.Windows.Automation.AutomationElement]::FromHandle($hw)
    [void]$rows.Add(@{title=$window.Current.Name;class=$window.Current.ClassName;fields=@(getFields $hw)})
   }}
   [IO.File]::WriteAllText($Out,($rows | ConvertTo-Json -Depth 6),(New-Object Text.UTF8Encoding($false)));return
  }
  $groups=@('Filters','Geometry','IMAGE TOOLS','Mix / Merge','MathPix','Channels')
  $scanning=!$StartAt
  foreach($item in $items | Where-Object {$_.path -in $groups -or ($OnlyGroup -and $_.path -eq $OnlyGroup) -or ($_.path -eq '1_Configure-Decode' -and $_.name -match '^Decoder settings|^RAW Digital :  Decoder settings')}){
   if(($OnlyGroup -and $item.path -ne $OnlyGroup) -or ($OnlyItem -and $item.name.Trim() -ne $OnlyItem.Trim())){continue}
   if(!$scanning){$scanning=($item.name.Trim() -eq $StartAt.Trim());if(!$scanning){continue}}
   $opened=openItem $item.path $item.name
   Start-Sleep -Milliseconds 600
   $fields=@()
   foreach($dialog in [AuditWindows]::Windows($proc.Id)){
    if($baseline -contains $dialog){continue}
    if($opened){$fields+=@(getFields $dialog)}
    [AuditWindows]::Close($dialog);Start-Sleep -Milliseconds 150
   }
   [void]$rows.Add(@{path=$item.path;name=$item.name;opened=$opened;fields=$fields})
   [IO.File]::WriteAllText($Out,($rows | ConvertTo-Json -Depth 6),(New-Object Text.UTF8Encoding($false)))
  }
  return
 }
 $opened=@{}
 foreach($menu in @($menus)+@($menus)){
  if($opened[$menu.Current.Name]){continue}
  $name=$menu.Current.Name;$before=@([AuditWindows]::Windows($proc.Id));click $main $menu $true;Start-Sleep -Milliseconds 250
  $popups=@([AuditWindows]::Windows($proc.Id) | Where-Object {$before -notcontains $_})
  foreach($popup in $popups){inspectPopup $popup $name 0;[AuditWindows]::Escape($popup)}
  if($rows | Where-Object {$_.path -eq $name}){$opened[$name]=$true}
  if(!($rows | Where-Object {$_.path -eq 'Menu' -and $_.name -eq $name})){[void]$rows.Add(@{path='Menu';name=$name})}
  Start-Sleep -Milliseconds 180
 }
 [IO.File]::WriteAllText($Out,($rows | ConvertTo-Json -Depth 4),(New-Object Text.UTF8Encoding($false)))
}finally{if(!$proc.HasExited){$proc.Kill();$proc.WaitForExit()}}
