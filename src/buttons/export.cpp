// buttons-export OUTDIR [COLORS [DARK_COLORS]] : renders KDE Oxygen-style window
// buttons (close, minimize, maximize, restore) for every state as
// OUTDIR/NAME_STATE[_dark]@{1x,2x}.png.
//
// The drawing follows KDE 4.11 Oxygen (KDE 4.14 workspace):
//   kwin/clients/oxygen/oxygenbutton.cpp     Button::paint, Button::drawIcon
//   kwin/clients/oxygen/oxygendecohelper.cpp DecoHelper::windecoButton
//   libs/oxygen/oxygenhelper.cpp       drawShadow, drawOuterGlow, calcLight/Dark/ShadowColor,
//                                    low/highThreshold (_shadowGain 1.5, _glowBias 0.6)
// with KDE's colour maths built from source (the kguiaddons checkout's KColorUtils) and
// KColorScheme::shade + StateEffects copied from kcolorscheme/src/kcolorscheme.cpp.
// Defaults to Oxygen.colors and OxygenDark.colors (contrast=7) when COLORS is omitted.
#include <kcolorutils.h>
#include <kcolorspaces_p.h>
#include "metrics.h"
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QRadialGradient>
#include <QSettings>
#include <cmath>
#include <cstdio>

namespace {
// --- KColorScheme (kcolorscheme.cpp) ---------------------------------------
enum ShadeRole { LightShade, MidlightShade, MidShade, DarkShade, ShadowShade };
QColor shade(const QColor &color, ShadeRole role, qreal contrast, qreal chromaAdjust = 0.0) {
  contrast = (1.0 > contrast ? (-1.0 < contrast ? contrast : -1.0) : 1.0);
  qreal y = KColorUtils::luma(color);
  qreal yi = 1.0 - y;
  if (y < 0.006) {
    switch (role) {
    case LightShade: return KColorUtils::shade(color, 0.05 + 0.95 * contrast, chromaAdjust);
    case MidShade: return KColorUtils::shade(color, 0.01 + 0.20 * contrast, chromaAdjust);
    case DarkShade: return KColorUtils::shade(color, 0.02 + 0.40 * contrast, chromaAdjust);
    default: return KColorUtils::shade(color, 0.03 + 0.60 * contrast, chromaAdjust);
    }
  }
  if (y > 0.93) {
    switch (role) {
    case MidlightShade: return KColorUtils::shade(color, -0.02 - 0.20 * contrast, chromaAdjust);
    case DarkShade: return KColorUtils::shade(color, -0.06 - 0.60 * contrast, chromaAdjust);
    case ShadowShade: return KColorUtils::shade(color, -0.10 - 0.90 * contrast, chromaAdjust);
    default: return KColorUtils::shade(color, -0.04 - 0.40 * contrast, chromaAdjust);
    }
  }
  qreal lightAmount = (0.05 + y * 0.55) * (0.25 + contrast * 0.75);
  qreal darkAmount = (-y) * (0.55 + contrast * 0.35);
  switch (role) {
  case LightShade: return KColorUtils::shade(color, lightAmount, chromaAdjust);
  case MidlightShade: return KColorUtils::shade(color, (0.15 + 0.35 * yi) * lightAmount, chromaAdjust);
  case MidShade: return KColorUtils::shade(color, (0.35 + 0.15 * y) * darkAmount, chromaAdjust);
  case DarkShade: return KColorUtils::shade(color, darkAmount, chromaAdjust);
  default: return KColorUtils::darken(KColorUtils::shade(color, darkAmount, chromaAdjust), 0.5 + 0.3 * y);
  }
}

// KDE 4 KColorUtils::tint quantizes each trial colour in its binary search.
QColor kde4Tint(const QColor &base, const QColor &color, qreal amount) {
  if (amount <= 0.0 || std::isnan(amount)) return base;
  if (amount >= 1.0) return color;
  const qreal baseLuma = KColorUtils::luma(base);
  auto trial = [&](qreal a) {
    KColorSpaces::KHCY result(KColorUtils::mix(base, color, pow(a, 0.3)));
    result.y = baseLuma + (result.y - baseLuma) * amount;
    return result.qColor();
  };
  const qreal otherLuma = KColorUtils::luma(color);
  const qreal ri = (baseLuma > otherLuma)
      ? (baseLuma + 0.05) / (otherLuma + 0.05)
      : (otherLuma + 0.05) / (baseLuma + 0.05);
  const qreal target = 1.0 + (ri + 1.0) * amount * amount * amount;
  qreal lo = 0, hi = 1;
  QColor result;
  for (int i = 0; i < 12; ++i) {
    const qreal a = 0.5 * (lo + hi);
    result = trial(a);
    const qreal ratio = KColorUtils::contrastRatio(base, result);
    if (ratio > target) hi = a; else lo = a;
  }
  return result;
}

// StateEffects from [ColorEffects:Inactive] / [ColorEffects:Disabled].
struct Effects {
  int intensity, color, contrast; // Intensity: 2 darken; Color: 1 desaturate; Contrast: 1 fade, 2 tint
  qreal intensityAmount, colorAmount, contrastAmount;
  bool enabled = true;
  QColor background(QColor c) const {
    if (!enabled) return c;
    if (intensity == 2) c = KColorUtils::darken(c, intensityAmount);
    if (color == 1) c = KColorUtils::darken(c, 0.0, 1.0 - colorAmount);
    return c;
  }
  QColor foreground(QColor fg, const QColor &bg) const {
    if (!enabled) return fg;
    if (contrast == 1) fg = KColorUtils::mix(fg, bg, contrastAmount);
    else if (contrast == 2) fg = kde4Tint(fg, bg, contrastAmount);
    return background(fg);
  }
};
const Effects defaultInactiveEffects{0, 1, 2, 0.0, -0.9, 0.25, true};
const Effects defaultDisabledEffects{2, 0, 1, 0.1, 0.0, 0.65, true};

struct Scheme {
  QColor buttonBackground, buttonText, windowBackground, windowText;
  QColor viewBackground, decorationHover, negativeText;
  qreal contrast = 0.7;
  Effects inactive = defaultInactiveEffects;
  Effects disabled = defaultDisabledEffects;
};
const Scheme defaultLightScheme{{223,220,217}, {34,31,30}, {214,210,208}, {34,31,30},
                                {255,255,255}, {110,214,255}, {191,3,3}, 0.7,
                                defaultInactiveEffects, defaultDisabledEffects};
const Scheme defaultDarkScheme{{57,53,50}, {255,234,225}, {38,36,35}, {255,232,223},
                               {30,29,29}, {255,229,208}, {191,3,3}, 0.7,
                               defaultInactiveEffects, defaultDisabledEffects};

QColor readColor(const QSettings &s, const QString &key, const QColor &fallback) {
  auto rgb = s.value(key).toStringList();
  if (rgb.size() < 3)
    return fallback;
  return QColor(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt());
}

Effects readEffects(const QSettings &s, const QString &group, const Effects &def) {
  Effects e = def;
  if (s.contains(group + "/Enable"))
    e.enabled = s.value(group + "/Enable").toBool();
  if (s.contains(group + "/IntensityEffect"))
    e.intensity = s.value(group + "/IntensityEffect").toInt();
  if (s.contains(group + "/IntensityAmount"))
    e.intensityAmount = s.value(group + "/IntensityAmount").toDouble();
  if (s.contains(group + "/ColorEffect"))
    e.color = s.value(group + "/ColorEffect").toInt();
  if (s.contains(group + "/ColorAmount"))
    e.colorAmount = s.value(group + "/ColorAmount").toDouble();
  if (s.contains(group + "/ContrastEffect"))
    e.contrast = s.value(group + "/ContrastEffect").toInt();
  if (s.contains(group + "/ContrastAmount"))
    e.contrastAmount = s.value(group + "/ContrastAmount").toDouble();
  return e;
}

bool loadScheme(const QString &path, Scheme &out) {
  if (!QFileInfo::exists(path))
    return false;
  QSettings s(path, QSettings::IniFormat);
  out = defaultLightScheme;
  out.buttonBackground = readColor(s, "Colors:Button/BackgroundNormal", out.buttonBackground);
  out.buttonText = readColor(s, "Colors:Button/ForegroundNormal", out.buttonText);
  out.windowBackground = readColor(s, "Colors:Window/BackgroundNormal", out.windowBackground);
  out.windowText = readColor(s, "Colors:Window/ForegroundNormal", out.windowText);
  out.viewBackground = readColor(s, "Colors:View/BackgroundNormal", out.viewBackground);
  QColor hoverFallback = readColor(s, "Colors:Window/DecorationHover",
      readColor(s, "Colors:Selection/BackgroundNormal", out.decorationHover));
  out.decorationHover = readColor(s, "Colors:View/DecorationHover", hoverFallback);
  out.negativeText = readColor(s, "Colors:Window/ForegroundNegative", out.negativeText);
  if (s.contains("KDE/contrast"))
    out.contrast = qBound(0.0, s.value("KDE/contrast").toDouble() / 10.0, 1.0);
  out.inactive = readEffects(s, "ColorEffects:Inactive", defaultInactiveEffects);
  out.disabled = readEffects(s, "ColorEffects:Disabled", defaultDisabledEffects);
  return true;
}

// --- Oxygen button helper (oxygenhelper.cpp) --------------------------------
const qreal shadowGain = 1.5, glowBias = 0.6;
bool lowThreshold(const QColor &c) { return KColorUtils::luma(shade(c, MidShade, 0.5)) > KColorUtils::luma(c); }
bool highThreshold(const QColor &c) { return KColorUtils::luma(shade(c, LightShade, 0.5)) < KColorUtils::luma(c); }
QColor alphaColor(QColor c, qreal a) {
  if (a >= 0 && a < 1.0) c.setAlphaF(a * c.alphaF());
  return c;
}
QColor calcLightColor(const QColor &c, qreal contrast) { return highThreshold(c) ? c : shade(c, LightShade, contrast); }
QColor calcDarkColor(const QColor &c, qreal contrast) {
  return lowThreshold(c) ? KColorUtils::mix(calcLightColor(c, contrast), c, 0.3 + 0.7 * contrast) : shade(c, MidShade, contrast);
}
QColor calcShadowColor(const QColor &c, qreal contrast) {
  QColor out = lowThreshold(c) ? KColorUtils::mix(Qt::black, c, c.alphaF())
                               : shade(KColorUtils::mix(Qt::black, c, c.alphaF()), ShadowShade, contrast);
  out.setAlpha(c.alpha());
  return out;
}
void drawShadow(QPainter &painter, const QColor &color, int size) {
  const qreal m(qreal(size - 2) * 0.5), offset(0.8), k0((m - 4.0) / m);
  QRadialGradient g(m + 1.0, m + offset + 1.0, m);
  for (int i = 0; i < 8; i++) {
    const qreal k1((k0 * qreal(8 - i) + qreal(i)) * 0.125);
    const qreal a((cos(M_PI * i * 0.125) + 1.0) * 0.30);
    g.setColorAt(k1, alphaColor(color, a * shadowGain));
  }
  g.setColorAt(1.0, alphaColor(color, 0.0));
  painter.save();
  painter.setBrush(g);
  painter.drawEllipse(QRectF(0, 0, size, size));
  painter.restore();
}
void drawOuterGlow(QPainter &painter, const QColor &color, int size) {
  const QRectF r(0, 0, size, size);
  const qreal m(qreal(size) * 0.5), width(3), bias(glowBias * qreal(14) / size);
  const qreal gm(m + bias - 0.9), k0((m - width + bias) / gm);
  QRadialGradient g(m, m, gm);
  for (int i = 0; i < 8; i++)
    g.setColorAt(k0 + qreal(i) * (1.0 - k0) / 8.0, alphaColor(color, 1.0 - sqrt(qreal(i) / 8)));
  painter.save();
  painter.setBrush(g);
  painter.drawEllipse(r);
  painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
  painter.setBrush(Qt::black);
  painter.drawEllipse(r.adjusted(width + 0.5, width + 0.5, -width - 1, -width - 1));
  painter.restore();
}

// DecoHelper::windecoButton, drawn straight into p (logical 21 x 21).
void windecoButton(QPainter &p, const QColor &color, const QColor &glow, bool sunken, qreal contrast) {
  p.save();
  p.setRenderHints(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  p.save();
  p.translate(0, -1.4);
  drawShadow(p, calcShadowColor(color, contrast), 21);
  p.restore();
  if (glow.isValid()) {
    p.save();
    p.translate(0, -1.4);
    drawOuterGlow(p, glow, 21);
    p.restore();
  }
  // setWindow(0, 0, 18, 18) on the 21 px window; Qt applies the world translations
  // that follow (and the one before, made with the same logical units) in 18-space.
  p.scale(21.0 / 18, 21.0 / 18);
  p.translate(0, (0.5 - 0.668));
  const QColor light(calcLightColor(color, contrast)), dark(calcDarkColor(color, contrast));
  {
    QLinearGradient lg(0, 1.665, 0, (12.33 + 1.665));
    lg.setColorAt(sunken ? 1 : 0, light);
    lg.setColorAt(sunken ? 0 : 1, dark);
    p.setBrush(lg);
    p.drawEllipse(QRectF(0.5 * (18 - 12.33), 1.665, 12.33, 12.33));
  }
  {
    const qreal penWidth(0.7);
    QLinearGradient lg(0, 1.665, 0, (2.0 * 12.33 + 1.665));
    lg.setColorAt(0, light);
    lg.setColorAt(1, dark);
    p.setPen(QPen(lg, penWidth));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QRectF(0.5 * (18 - 12.33 + penWidth), (1.665 + penWidth), (12.33 - penWidth), (12.33 - penWidth)));
  }
  p.restore();
}

enum Kind { Close, Minimize, Maximize, Restore };
void drawIcon(QPainter &p, Kind kind) { // KDE 4 Button::drawIcon in a 22-unit window
  switch (kind) {
  case Minimize:
    p.drawLine(QPointF(7.5, 9.5), QPointF(10.5, 12.5));
    p.drawLine(QPointF(10.5, 12.5), QPointF(13.5, 9.5));
    break;
  case Maximize:
    p.drawLine(QPointF(7.5, 11.5), QPointF(10.5, 8.5));
    p.drawLine(QPointF(10.5, 8.5), QPointF(13.5, 11.5));
    break;
  case Restore:
    p.save();
    p.translate(1.5, 1.5);
    p.drawPolygon(QPolygon() << QPoint(9, 6) << QPoint(12, 9) << QPoint(9, 12) << QPoint(6, 9));
    p.restore();
    break;
  case Close:
    p.drawLine(QPointF(7.5, 7.5), QPointF(13.5, 13.5));
    p.drawLine(QPointF(13.5, 7.5), QPointF(7.5, 13.5));
    break;
  }
}

// Button::paint without animation. States: active, inactive (window not key),
// hover, pressed (hovered and sunken), disabled (button not available).
// size is the button size in points: KDE 4's ButtonDefault is 20.
QImage render(Kind kind, const QString &state, int size, int scale, const Scheme &scheme) {
  const bool active = state != "inactive";
  const bool hovered = state == "hover" || state == "pressed";
  // KDE 4 uses Window/WindowText for Close and Button/ButtonText otherwise.
  const QColor activeBase = kind == Close ? scheme.windowBackground : scheme.buttonBackground;
  const QColor activeText = kind == Close ? scheme.windowText : scheme.buttonText;
  QColor base = active ? activeBase : scheme.inactive.background(activeBase);
  if (state == "disabled") base = scheme.disabled.background(activeBase);
  QColor color = activeText;
  if (state == "inactive") {
    const QColor inactiveText = scheme.inactive.foreground(activeText, activeBase);
    const qreal target = qMax(qreal(2.5), KColorUtils::contrastRatio(
        activeBase, KColorUtils::mix(activeBase, activeText, 0.4)));
    if (KColorUtils::contrastRatio(base, inactiveText) >= target) {
      qreal lo = 0, hi = 1;
      for (int i = 0; i < 16; ++i) {
        const qreal a = 0.5 * (lo + hi);
        color = KColorUtils::mix(base, inactiveText, a);
        const qreal ratio = KColorUtils::contrastRatio(base, color);
        if (std::abs(ratio - target) < 0.01) break;
        if (ratio > target) hi = a; else lo = a;
      }
    } else color = inactiveText;
  } else if (state == "disabled") {
    color = scheme.disabled.foreground(activeText, activeBase);
  }
  QColor glow;
  if (hovered) {
    glow = kind == Close ? scheme.negativeText : scheme.decorationHover; // helper negativeText/hoverColor (View set)
    color = glow;
  }
  QImage image(size * scale, size * scale, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);
  QPainter p(&image);
  // KDE 4 passes (21*size)/22 to an integer pixmap size: 21 px for 22.
  const int slabSize = 21 * size / 22;
  const qreal offset = 0.5 * (size - slabSize);
  QImage slab(slabSize * scale, slabSize * scale, QImage::Format_ARGB32_Premultiplied);
  slab.fill(Qt::transparent);
  {
    QPainter slabPainter(&slab);
    slabPainter.scale(qreal(slabSize) * scale / 21.0, qreal(slabSize) * scale / 21.0);
    windecoButton(slabPainter, base, glow, state == "pressed", scheme.contrast);
  }
  p.drawImage(QPointF(offset * scale, offset * scale), slab);
  p.setRenderHints(QPainter::Antialiasing);
  p.translate(offset * scale, offset * scale);
  p.scale(qreal(size) * scale / 22.0, qreal(size) * scale / 22.0);
  const qreal width(1.2);
  p.setBrush(Qt::NoBrush);
  p.translate(0, 1.5);
  p.setPen(QPen(calcLightColor(base, scheme.contrast), width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  drawIcon(p, kind);
  p.translate(0, -1.5);
  p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  drawIcon(p, kind);
  return image;
}
} // namespace

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  if (argc < 2 || argc > 4) {
    fprintf(stderr, "usage: buttons-export OUTDIR [COLORS [DARK_COLORS]]\n");
    return 2;
  }
  Scheme lightScheme = defaultLightScheme;
  Scheme darkScheme = defaultDarkScheme;
  if (argc >= 3) {
    QString colorsPath = QString::fromLocal8Bit(argv[2]);
    if (!loadScheme(colorsPath, lightScheme)) {
      fprintf(stderr, "cannot read color scheme %s\n", argv[2]);
      return 1;
    }
    if (argc == 4) {
      if (!loadScheme(QString::fromLocal8Bit(argv[3]), darkScheme)) {
        fprintf(stderr, "cannot read color scheme %s\n", argv[3]);
        return 1;
      }
    } else {
      QFileInfo info(colorsPath);
      QString siblingDark = info.dir().filePath("OxygenDark.colors");
      if (info.fileName() == "Oxygen.colors" && QFileInfo::exists(siblingDark)) {
        loadScheme(siblingDark, darkScheme);
      } else {
        darkScheme = lightScheme;
      }
    }
  }
  const int size = MAK4_BUTTON_LOGICAL_SIZE;
  QDir().mkpath(argv[1]);
  const char *kinds[] = {"close", "minimize", "maximize", "restore"};
  int count = 0;
  for (int k = 0; k < 4; k++)
    for (auto state : {"active", "inactive", "hover", "pressed", "disabled"})
      for (int scale : {1, 2})
        for (bool dark : {false, true}) {
          auto path = QString("%1/%2_%3%4@%5x.png").arg(argv[1], kinds[k], state,
                                                       dark ? "_dark" : "").arg(scale);
          if (!render(Kind(k), state, size, scale, dark ? darkScheme : lightScheme).save(path)) {
            fprintf(stderr, "cannot write %s\n", qPrintable(path));
            return 1;
          }
          count++;
      }
  printf("Wrote %d button images to %s\n", count, argv[1]);
  return 0;
}
