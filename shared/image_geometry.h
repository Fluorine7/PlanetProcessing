#pragma once
#include <QSet>
#include <QString>

// Operations known to retain the source pixel grid and planet position.
// Unknown transforms conservatively end the calibration's applicability.
inline bool preservesImageGeometry(const QString& id){
    static const QSet<QString> fixed{
        "convert","stretch","autostf","wavelet","wavelet-layers","rwv-wavelets","rl","wiener","unsharp","local-enhance",
        "banding","chroma","background-plane","panel-arithmetic","panel-swap","panel-levels","panel-notch","panel-kernel",
        "panel-psf-apply","panel-clone","color-calibrate","extract-channel","hotpixels","debayer","difference","lrgb",
        "astro-noise","astro-hsl","astro-motion","astro-equalize","astro-local","astro-hdr","registax-filter",
        "menu-gaussian","menu-median","menu-impulse","menu-vancittert","menu-invert","menu-gamma","menu-rgb-gain",
        "menu-saturation","menu-threshold","imppg-rl","imppg-usm","imppg-fixed-usm","imppg-awb","imppg-normal",
        "imppg-exposure","imppg-curve","imppg-points","imppg-channel","disk-calibration","pipp-exposure","pipp-mono","pipp-histogram"
    };
    return fixed.contains(id);
}
