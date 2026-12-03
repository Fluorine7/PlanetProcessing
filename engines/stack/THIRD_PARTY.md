# Third-party runtime and references

The application is independently implemented in C++ and uses the Windows SDK
(Win32, COM, Windows Imaging Component, Video for Windows) and Microsoft OpenMP runtime.

`vcomp140.dll` is the Microsoft Visual C++ x64 OpenMP redistributable supplied
with the installed Visual Studio Build Tools. Copyright Microsoft Corporation.
It remains governed by Microsoft's applicable Visual Studio redistribution terms.
No AutoStakkert binaries, images, icons, source, or documentation are distributed.

Optional Python benchmark scripts depend on NumPy, OpenCV, scikit-image and
tifffile. The optional video importer invokes an existing FFmpeg installation.
These Python packages and FFmpeg are not bundled in the application archive.

The development-only AS4 comparison runner uses a private copy of the user's
installed executable in reports/. Its attempted session command did not produce
an output in this validation round. Existing user-owned TIFFs are used as
comparators; no AS4 executable or user test image is included in the release.

SER format compatibility follows the public SER v3 format and the commonly used
Siril/SER Player endianness convention (header 0 = little endian, 1 = big endian).

The experimental Fourier accumulation is an independent implementation inspired by
Delbracio and Sapiro, "Burst Deblurring: Removing Camera Shake Through Fourier
Burst Accumulation", CVPR 2015, DOI 10.1109/CVPR.2015.7298852. It adds local
destretching, signal/noise gating and residual fusion. No paper companion code
is copied or distributed. Primary paper:
https://openaccess.thecvf.com/content_cvpr_2015/papers/Delbracio_Burst_Deblurring_Removing_2015_CVPR_paper.pdf
