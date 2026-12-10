# 图像处理软件怎样让用户边看边调

这份笔记依据软件开发者的操作手册和示例，记录调参时怎样观察图像、怎样看出某一步的贡献，以及怎样把选定的设置用于整图或一批图像。

## 行星与月面处理

- **在 AstroSurface 里权衡细节与噪声。** 打开 `Wavelets-Deconvolution`，在大图上框出感兴趣区域（ROI）。先微调高频小波的尺度和强度，再看噪声预滤波的影响。换个区域可以立刻检查同一组参数。大多数调节有独立预览开关，窗口还有总预览。确定后点 `DoAll` 将当前设置应用到整帧。`SaveP` 和 `LoadP` 用来保存和载入参数。[作者的操作图解](https://astrosurface.com/manuels/tutowavelets-english.pdf)

- **在 RegiStax 6 里按小波层找出噪声从哪里来。** 官方的柏拉图环形山示例先提高第 1 层强度，再打开 `Linked Wavelets` 观察小坑细节。提高第 2 层后噪声也变强，于是分别调第 1、2 层的降噪，并重新平衡锐化强度。大图上的处理区随参数刷新，点 `Do All` 可处理全幅。若锐化后才显出叠加接缝，还能显示对齐点、停用可疑点，再运行叠加。[月面示例](https://www.astronomie.be/registax/linkedwavelets.html) · [小波页操作](https://astronomie.be/registax/previewv6-3.html)

- **在 ImPPG 里用一块小样调好反卷积，再复用整套设置。** 鼠标左拖框出小块纹理，调节 Lucy–Richardson 反卷积的高斯核宽度 σ。重新框选会取消上一轮计算。滚轮缩放，中键或右键拖动平移。调整色调曲线时，背后的直方图显示当前选区经过前面步骤、进入曲线之前的亮度分布。点 `Edit → Select (and process) all` 处理整图。同一组观测可保存 XML 设置，再在 `File → Batch processing` 中选择输入图像和输出目录。[作者使用手册](https://github.com/GreatAttractor/imppg#readme) · [作者实拍处理示例](https://greatattractor.github.io/imppg/tutorial/tutorial_en.html)

## 快捷增强软件

### DxO PhotoLab 与 PureRAW 的局部检查和批量输出

PhotoLab 的放大镜可以移到图上不同位置，检查降噪和锐度。PureRAW 提供带预览的处理入口。用一张代表图比较原始 RAW 和校正效果，调整降噪、光学校正，再选择立即处理或加入队列。查看细节和启动整批计算是两个独立动作。[PhotoLab 界面](https://userguides.dxo.com/en/photolab/the-interface) · [PureRAW 处理流程](https://userguides.dxo.com/en/pureraw/workflow-in-standalone-mode)

### 用 Nik Collection 从预设开始局部调整

在 Color Efex 点一个预设，右栏就会展开组成效果的滤镜。可以拖动滤镜改变顺序，微调后存成自己的预设。要只改某个区域，直接在画面落一个 U Point 控制点，拖圆圈定范围，再收放亮度、色度的选择范围。打开黑白蒙版，就能看到哪些像素实际受影响。[Color Efex](https://userguides.dxo.com/en/nikcollection/color-efex) · [U Point 与预设](https://userguides.dxo.com/en/nikcollection/shared-interface-and-tools)

### 在 Topaz Photo 中检查自动建议

开启 Autopilot 后，导入照片会分析噪声、模糊程度等，并用绿色标记自动选中的增强项和参数。打开 Sharpen 或 Denoise，可以调整设置、用画笔修正作用范围。在 100% 下用分屏或并排视图核对细节，最后再导出。多选图片也可以让 Autopilot 分别分析。[Autopilot](https://docs.topazlabs.com/topaz-photo/functions/autopilot-and-configuration) · [作用区域](https://docs.topazlabs.com/topaz-photo/selection) · [预览与导出](https://docs.topazlabs.com/topaz-photo/quick-start)

## 在 PlanetProcessing 中怎样处理一幅月面图

建议用下面的月坑精修操作检验工作台。以 100% 倍率同时框住一段明亮坑壁和一块平坦月海，前者用来看边缘有没有多出一道亮圈，后者用来看颗粒是否变粗。边看这块区域边选点扩散函数（PSF）、调反卷积，再加入小波。临时关闭小波可以单看反卷积的贡献，切原图则比较全部调整。换到第二个月坑检查同一组参数，最后选择“应用到全图”。如果目标是只增强特定月坑，则显式启用局部蒙版，让使用者能看清正式输出的范围。

## 工作台中的入口

打开工具树里的图像工具、素材窗口的 **图像精修**，或叠加结果的 **精修此结果**，都可以继续编辑当前图像的步骤列表。

| 借鉴的操作 | 在 PlanetProcessing 中操作 |
| --- | --- |
| AstroSurface 同屏联调 | 在 PSF 页调整光学参数，点 **使用此核反卷积**。展开 **联调 PSF、细节与降噪**，可在画布旁调整口径、迭代、高频和抑噪。按 Shift 拖出试算框，勾选 **仅预览选区**。核强度图按对数显示，反卷积使用线性权重。 |
| RegiStax 逐层检查与重叠 | 在 **六层小波 → RWV 分层** 设置各层增益、锐化和降噪尺度。用 **仅看第 n 层增强** 检查单层，再切回整链。工作台生成的叠加图可从 **更多 → 返回叠加并检查对齐点** 找到原序列和参考图，右击移除可疑 AP 后重新运行。新结果可从 **与上次叠加按当前配方对照** 同倍率并排检查。 |
| ImPPG 小区试算与曲线 | 重画试算框可快速换区，滚轮缩放、拖动平移。**多点色调曲线** 的背景直方图取自曲线前各启用步骤的线性像素，沿用当前检查区域。**更多** 中可保存、载入精修配方，再送入批处理。 |
| DxO 原尺寸细看与队列 | 勾选 **细节窗**，在全图上移动指针检查 1:1 原始像素。勾选 **原图对照** 可在细节窗内分屏。**用当前配方处理多张图…** 打开图像容器，可加入已打开的素材并运行配方队列。 |
| Nik 可拆预设与局部控制点 | 载入精修配方后可编辑、旁路、重排并另存各步。**选区反卷积与小波 → 在图上放控制点并拉出半径** 指定范围，亮度和颜色容差决定覆盖强度，单通道图按亮度选择。**查看实际混合蒙版** 显示正式处理使用的权重。 |
| Topaz 快捷起步 | **更多 → 根据当前图像建议细节参数** 在代表图上采样。亮度介于 0.01 和 0.99 的像素用于估计中间调残差噪声和梯度第 80 百分位。噪声超过 0.007 时建议半径 1 px 的中值滤波。梯度超过 0.002 时建议第 1 层小波，较高噪声采用 12% 增益和 35% 抑噪，否则用 25% 和 10%。新增步骤标明 **自动建议**，可修改、关闭或移除。用 **框选此步的正式作用范围** 可将单个建议限制在选定区域。 |

**应用整链到全图** 使用启用的步骤和正式蒙版。试算框、分屏、细节窗和 STF 只影响显示。需保留独立核文件时，在 PSF 页选择 **更多 → 单独生成 PSF 核图像**。对齐点和盘面定标依赖来源记录，外来图片可从手动参数开始。

[木星实拍与衍射核](workbench/01-jupiter-psf.png) · [月面反卷积](workbench/03-copernicus-rl.png) · [控制点实际蒙版](workbench/04-copernicus-mask.png) · [重叠时的对齐点](workbench/05-stack-revisit.png) · [同配方比较新旧叠加](workbench/06-restack-comparison.png) · [macOS 应用包中的木星工作区](workbench/07-packaged-macos.png)。月面验收使用哥白尼环形山的轨道器实拍图。[NASA/JPL/USGS 原图与说明](https://science.nasa.gov/photojournal/limb-of-copernicus-impact-crater/)

木星截图使用仓库中的 `examples/木星实拍`。月面队列的第二张输入由同一实拍图的线性亮度乘以 0.92 得到。AP 验收使用由木星实拍图生成的四帧受控序列，经过正式叠加、删点和重新叠加。两次结果分别经过相同的中间调设置，便于复核配方是否沿用。
