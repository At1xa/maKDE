// aurorae-export THEME_DIR OUTDIR [COLORS]: renders an Aurorae KWin decoration's buttons.
#include "../dock/kde-svg.hpp"
#include "metrics.h"
#include <cstdio>
#include <memory>

static std::unique_ptr<QSvgRenderer> loadButton(const QDir &theme, const QString &name, const QString &css) {
  for (auto ext : {".svgz", ".svg"}) {
    QString path = theme.filePath(name + ext);
    if (!QFileInfo::exists(path))
      continue;
    QByteArray bytes = readSvgBytes(path);
    if (bytes.isEmpty())
      continue;
    auto svg = std::make_unique<QSvgRenderer>(recolourSvg(bytes, css));
    if (svg->isValid())
      return svg;
  }
  return nullptr;
}

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  if (argc != 3 && argc != 4) {
    fputs("usage: aurorae-export THEME_DIR OUTDIR [COLORS]\n", stderr);
    return 2;
  }
  QDir theme(QString::fromLocal8Bit(argv[1])), out(QString::fromLocal8Bit(argv[2]));
  QString css = argc == 4 ? kdeStyleSheet(QString::fromLocal8Bit(argv[3]), false) : QString();
  QString rcPath = theme.filePath(theme.dirName() + "rc");
  if (!QFileInfo::exists(rcPath))
    if (QStringList rcs = theme.entryList({"*rc"}, QDir::Files); !rcs.isEmpty())
      rcPath = theme.filePath(rcs.first());
  QSettings rc(rcPath, QSettings::IniFormat);
  double bw = rc.value("General/ButtonWidth", MAK4_BUTTON_LOGICAL_SIZE).toDouble(),
         bh = rc.value("General/ButtonHeight", MAK4_BUTTON_LOGICAL_SIZE).toDouble();
  if (bw <= 0 || bh <= 0) {
    fputs("aurorae-export: invalid button size\n", stderr);
    return 1;
  }
  QDir().mkpath(out.path());
  const char *kinds[] = {"close", "minimize", "maximize", "restore"};
  const char *states[] = {"active", "inactive", "hover", "pressed", "disabled"};
  const QStringList chains[] = {{"active-center"}, {"inactive-center", "active-center"},
                                {"hover-center", "active-center"}, {"pressed-center", "hover-center", "active-center"},
                                {"deactivated-center", "inactive-center", "active-center"}};
  for (auto kind : kinds) {
    auto svg = loadButton(theme, kind, css);
    if (!svg && !strcmp(kind, "restore"))
      svg = loadButton(theme, "maximize", css);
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
        for (auto dark : {"", "_dark"}) {
          QString name = QString("%1_%2%3@%4x.png").arg(kind, states[s], dark).arg(scale);
          if (!renderSvgElement(*svg, element, int(side), int(side), out.filePath(name), false, &target)) {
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
