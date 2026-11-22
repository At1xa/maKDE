// aurorae-export THEME_DIR OUTDIR [COLORS]: renders an Aurorae (generic SVG)
// KWin decoration's buttons into OUTDIR/NAME_STATE[_dark]@{1x,2x}.png.
// Aurorae keeps one SVG per button (close, minimize, maximize, restore, .svg or .svgz)
// with an element per state; THEME_DIR/NAMErc [General] ButtonWidth and ButtonHeight
// give its size, fitted into the 22 pt square the window-button runtime draws.
// States: active, inactive, hover and pressed are Aurorae's active-, inactive-,
// hover- and pressed-center; disabled is deactivated-center. A missing state falls
// back as Aurorae does: pressed to hover, hover and inactive to active, deactivated
// to inactive; restore falls back to maximize. Aurorae has no dark variant, so the
// dark files repeat the normal artwork unless a scheme recolours them.
#include "metrics.h"
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSettings>
#include <QSvgRenderer>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cstdio>
#include <dlfcn.h>
#include <memory>

static QByteArray readSvgBytes(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
    return {};
  QByteArray raw = file.readAll();
  if (raw.size() >= 2 && (unsigned char)raw[0] == 0x1f && (unsigned char)raw[1] == 0x8b) {
    using gzopen_fn = void *(*)(const char *, const char *);
    using gzread_fn = int (*)(void *, void *, unsigned);
    using gzeof_fn = int (*)(void *);
    using gzerror_fn = const char *(*)(void *, int *);
    using gzclose_fn = int (*)(void *);
    static void *libz = dlopen("/usr/lib/libz.1.dylib", RTLD_LAZY);
    static auto p_gzopen = libz ? (gzopen_fn)dlsym(libz, "gzopen") : nullptr;
    static auto p_gzread = libz ? (gzread_fn)dlsym(libz, "gzread") : nullptr;
    static auto p_gzeof = libz ? (gzeof_fn)dlsym(libz, "gzeof") : nullptr;
    static auto p_gzerror = libz ? (gzerror_fn)dlsym(libz, "gzerror") : nullptr;
    static auto p_gzclose = libz ? (gzclose_fn)dlsym(libz, "gzclose") : nullptr;
    if (!p_gzopen || !p_gzread || !p_gzclose)
      return {};
    void *gz = p_gzopen(QFile::encodeName(path).constData(), "rb");
    if (!gz)
      return {};
    QByteArray out;
    char buf[65536];
    int n;
    while ((n = p_gzread(gz, buf, sizeof(buf))) > 0)
      out.append(buf, n);
    int gzerr = 0;
    if (n < 0 || (p_gzeof && !p_gzeof(gz)))
      gzerr = -1;
    if (!gzerr && p_gzerror)
      p_gzerror(gz, &gzerr);
    int crc = p_gzclose(gz);
    if (gzerr != 0 || crc != 0)
      return {};
    return out;
  }
  return raw;
}

static QString styleSheet(const QString &path) {
  static const struct { const char *name, *group, *key; } roles[] = {
      {"Text", "Window", "ForegroundNormal"}, {"Background", "Window", "BackgroundNormal"},
      {"Highlight", "Selection", "BackgroundNormal"}, {"HighlightedText", "Selection", "ForegroundNormal"},
      {"PositiveText", "Window", "ForegroundPositive"}, {"NeutralText", "Window", "ForegroundNeutral"},
      {"NegativeText", "Window", "ForegroundNegative"}};
  QSettings colors(path, QSettings::IniFormat);
  QString css;
  for (auto &r : roles) {
    auto rgb = colors.value(QString("Colors:%1/%2").arg(r.group, r.key)).toStringList();
    if (rgb.size() >= 3) {
      QColor c(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt());
      css += QString(".ColorScheme-%1{color:%2;}").arg(r.name, c.name());
    }
  }
  return css;
}

static QByteArray recolour(const QByteArray &contents, const QString &css) {
  if (css.isEmpty() || !contents.contains("current-color-scheme"))
    return contents;
  QByteArray out;
  QBuffer buffer(&out);
  buffer.open(QIODevice::WriteOnly);
  QXmlStreamReader reader(contents);
  QXmlStreamWriter writer(&buffer);
  while (!reader.atEnd()) {
    if (reader.readNext() == QXmlStreamReader::StartElement && reader.qualifiedName() == QLatin1String("style") &&
        reader.attributes().value(QLatin1String("id")) == QLatin1String("current-color-scheme")) {
      writer.writeStartElement(QLatin1String("style"));
      writer.writeAttributes(reader.attributes());
      writer.writeCharacters(css);
      writer.writeEndElement();
      while (!reader.atEnd() && reader.tokenType() != QXmlStreamReader::EndElement)
        reader.readNext();
      if (reader.tokenType() != QXmlStreamReader::EndElement)
        return {};
    } else if (reader.tokenType() != QXmlStreamReader::Invalid) {
      writer.writeCurrentToken(reader);
    }
  }
  if (reader.hasError())
    return {};
  return out;
}

static std::unique_ptr<QSvgRenderer> load(const QDir &theme, const QString &name, const QString &css) {
  for (auto ext : {".svgz", ".svg"}) {
    QString path = theme.filePath(name + ext);
    if (QFileInfo::exists(path)) {
      QByteArray bytes = readSvgBytes(path);
      if (bytes.isEmpty())
        continue;
      auto svg = std::make_unique<QSvgRenderer>(recolour(bytes, css));
      if (svg->isValid())
        return svg;
    }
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
  QString css = argc == 4 ? styleSheet(QString::fromLocal8Bit(argv[3])) : QString();
  QString rcPath = theme.filePath(theme.dirName() + "rc");
  if (!QFileInfo::exists(rcPath)) {
    QStringList rcs = theme.entryList({"*rc"}, QDir::Files);
    if (!rcs.isEmpty())
      rcPath = theme.filePath(rcs.first());
  }
  QSettings rc(rcPath, QSettings::IniFormat);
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
    auto svg = load(theme, kind, css);
    if (!svg && !strcmp(kind, "restore"))
      svg = load(theme, "maximize", css);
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
