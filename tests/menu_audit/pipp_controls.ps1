param([string]$Exe,[string]$Out)
$ErrorActionPreference="Stop"
Add-Type -AssemblyName System.Windows.Forms
$a=[Reflection.Assembly]::LoadFrom($Exe)
$form=[Activator]::CreateInstance($a.GetType("PIPP_Application.Form1"))
$rows=New-Object System.Collections.ArrayList
function menu($items,$parent){
 foreach($item in $items){
  if($item.Text -and $item.Text -ne "-"){
   [void]$rows.Add(@{path=$parent;name=$item.Name;type="Menu";text=$item.Text})
   if($item.DropDownItems){menu $item.DropDownItems ($parent+"/"+$item.Text)}
  }
 }
}
function scan($control,$parent){
 $cls=$control.GetType().Name
 $row=@{path=$parent;type=$cls;name=$control.Name;text=$control.Text}
 foreach($k in "Minimum","Maximum","Increment","DecimalPlaces","Value","Checked","SelectedIndex"){
  if($null -ne $control.PSObject.Properties[$k]){$row[$k]= $control.$k}
 }
 if($cls -eq "ComboBox"){$row["choices"]=@($control.Items | ForEach-Object {$_.ToString()})}
 if($cls -eq "MenuStrip"){menu $control.Items "Menu"}
 if($cls -notmatch '^(Panel|SplitContainer|TabControl|TableLayoutPanel|PictureBox|ToolStrip|MenuStrip|StatusStrip|FlowLayoutPanel|SplitterPanel|HScrollBar|VScrollBar)$'){
  [void]$rows.Add($row)
 }
 $path=$parent
 if($cls -in 'TabPage','GroupBox'){ $path=$parent+"/"+$control.Text }
 foreach($child in $control.Controls){scan $child $path}
}
try{scan $form "PIPP";[IO.File]::WriteAllText($Out,($rows | ConvertTo-Json -Depth 5),(New-Object Text.UTF8Encoding($false)))}finally{$form.Dispose()}
