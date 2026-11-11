// aurorae-export THEME_DIR OUTDIR: renders an Aurorae (generic SVG) KWin decoration's
// buttons into the same files as the Oxygen exporter, OUTDIR/NAME_STATE[_dark]@{1x,2x}.png.
// Aurorae keeps one SVG per button (close, minimize, maximize, restore, .svg or .svgz)
// with an element per state; THEME_DIR/NAMErc [General] ButtonWidth and ButtonHeight
// give its size, fitted into the 22 pt square the window-button runtime draws.
// States: active, inactive, hover and pressed are Aurorae's active-, inactive-,
// hover- and pressed-center; disabled is deactivated-center. A missing state falls
// back as Aurorae does: pressed to hover, hover and inactive to active, deactivated
// to inactive; restore falls back to maximize. Aurorae has no dark variant, so the
// dark files repeat the normal artwork.
#include "metrics.h"
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSettings>
#include <QSvgRenderer>
#include <cstdio>
#include <memory>

static std::unique_ptr<QSvgRenderer> load(const QDir &theme, const QString &name) {
  for (auto ext : {".svgz", ".svg"}) {
    QString path = theme.filePath(name + ext);
    if (QFileInfo::exists(path)) {
      auto svg = std::make_unique<QSvgRenderer>(path);
      if (svg->isValid())
        return svg;
    }
  }
  return nullptr;
}

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  if (argc != 3) {
    fputs("usage: aurorae-export THEME_DIR OUTDIR\n", stderr);
    return 2;
  }
  QDir theme(QString::fromLocal8Bit(argv[1])), out(QString::fromLocal8Bit(argv[2]));
  QSettings rc(theme.filePath(theme.dirName() + "rc"), QSettings::IniFormat);
  double bw = rc.value("General/ButtonWidth", MAK4_BUTTON_LOGICAL_SIZE).toDouble(), bh = rc.value("General/ButtonHeight", MAK4_BUTTON_LOGICAL_SIZE).toDouble();
  if (bw <= 0 || bh <= 0) {
    fputs("aurorae-export: invalid button size\n", stderr);
    return 1;
  }
  QDir().mkpath(out.path());
  const char *kinds[] = {"close", "minimize", "maximize", "restore"};
  const char *states[] = {"active", "inactive", "hover", "pressed", "disabled"};
  // Element tried for each state, in Aurorae's fallback order.
  const QStringList chains[] = {{"active-center"},
                                {"inactive-center", "active-center"},
                                {"hover-center", "active-center"},
                                {"pressed-center", "hover-center", "active-center"},
                                {"deactivated-center", "inactive-center", "active-center"}};
  for (auto kind : kinds) {
    auto svg = load(theme, kind);
    if (!svg && !strcmp(kind, "restore"))
      svg = load(theme, "maximize");
    if (!svg) {
      fprintf(stderr, "aurorae-export: no %s button in %s\n", kind, argv[1]);
      return 1;
    }
    for (int s = 0; s < 5; s++) {
      QString element;
      for (auto &id : chains[s])
        if (svg->elementExists(id)) {
          element = id;
          break;
        }
      if (element.isEmpty()) {
        fprintf(stderr, "aurorae-export: %s has no %s element\n", kind, states[s]);
        return 1;
      }
      for (int scale = 1; scale <= 2; scale++) {
        double side = double(MAK4_BUTTON_LOGICAL_SIZE) * scale, fit = std::min(side / bw, side / bh);
        QRectF target((side - bw * fit) / 2, (side - bh * fit) / 2, bw * fit, bh * fit);
        QImage image(int(side), int(side), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        svg->render(&p, element, target);
        p.end();
        for (auto dark : {"", "_dark"}) {
          QString name = QString("%1_%2%3@%4x.png").arg(kind, states[s], dark).arg(scale);
          if (!image.save(out.filePath(name))) {
            fprintf(stderr, "aurorae-export: cannot write %s\n", qPrintable(name));
            return 1;
          }
        }
      }
    }
  }
  printf("Exported Aurorae buttons from %s.\n", argv[1]);
  return 0;
}
