// Extracts a Plasma theme's FrameSvg pieces using the same SVG engine as KDE (QtSvg).
// usage: panel-export [--solid] [--data-dir DIR] PANEL.svg[z]|THEME OUTPUT_DIR [COLORS]
// COLORS, a KColorScheme file, recolours the SVG's current-color-scheme stylesheet as
// KSvg does (ImageSetPrivate::svgStyleSheet, SharedSvgRenderer::load).
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSettings>
#include <QSvgRenderer>
#include <QTextStream>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <dlfcn.h>
#include <iostream>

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

static QString kdeDataDir(const QString &overrideDir) {
  if (!overrideDir.isEmpty())
    return overrideDir;
  QByteArray env = qgetenv("MAK4_DATA_DIR");
  if (!env.isEmpty())
    return QString::fromLocal8Bit(env);
  env = qgetenv("XDG_DATA_HOME");
  if (!env.isEmpty())
    return QString::fromLocal8Bit(env) + "/mak4";
  env = qgetenv("HOME");
  if (!env.isEmpty())
    return QString::fromLocal8Bit(env) + "/.local/share/mak4";
  return {};
}

static bool isThemeDir(const QString &dir) {
  if (!QFileInfo(dir).isDir())
    return false;
  return QFileInfo(dir + "/widgets").isDir() || QFileInfo(dir + "/solid").isDir() ||
         QFileInfo::exists(dir + "/colors") || QFileInfo::exists(dir + "/plasmarc");
}

static QString findThemeDir(const QString &nameOrDir, const QString &dataDir) {
  if (QFileInfo(nameOrDir).isDir())
    return QDir(nameOrDir).absolutePath();
  QStringList candidates;
  if (!dataDir.isEmpty())
    candidates << dataDir + "/plasma/desktoptheme/" + nameOrDir;
  candidates << "vendor/oxygen/desktoptheme/" + nameOrDir
             << "vendor/libplasma/src/desktoptheme/" + nameOrDir
             << "oxygen/desktoptheme/" + nameOrDir
             << "libplasma/src/desktoptheme/" + nameOrDir;
  for (const auto &c : candidates)
    if (isThemeDir(c))
      return QDir(c).absolutePath();
  return {};
}

static QStringList splitThemes(const QString &value) {
  QStringList out;
  for (const auto &part : value.split(',', Qt::SkipEmptyParts)) {
    QString t = part.trimmed();
    if (!t.isEmpty() && !out.contains(t))
      out << t;
  }
  return out;
}

static QStringList readFallbackNames(const QString &themeDir) {
  QStringList out;
  auto addValue = [&](const QString &v) {
    for (const auto &item : splitThemes(v))
      if (!out.contains(item))
        out << item;
  };
  auto addJson = [&](const QJsonValue &val) {
    if (val.isString()) {
      addValue(val.toString());
    } else if (val.isArray()) {
      for (const auto &el : val.toArray())
        if (el.isString())
          addValue(el.toString());
    }
  };

  QString rcPath = themeDir + "/plasmarc";
  if (QFileInfo::exists(rcPath)) {
    QSettings rc(rcPath, QSettings::IniFormat);
    addValue(rc.value("Settings/FallbackTheme").toString());
  }
  for (const auto &metaName : {"metadata.json", "metadata.json.cmake"}) {
    QFile f(themeDir + "/" + metaName);
    if (f.open(QIODevice::ReadOnly)) {
      QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
      for (const char *k : {"X-Plasma-FallbackTheme", "Inherits"})
        addJson(obj.value(k));
      QJsonObject kp = obj.value("KPlugin").toObject();
      for (const char *k : {"X-Plasma-FallbackTheme", "Inherits"})
        addJson(kp.value(k));
    }
  }
  QString mdPath = themeDir + "/metadata.desktop";
  if (QFileInfo::exists(mdPath)) {
    QSettings md(mdPath, QSettings::IniFormat);
    addValue(md.value("Desktop Entry/X-Plasma-FallbackTheme").toString());
    addValue(md.value("Desktop Entry/Inherits").toString());
  }
  return out;
}

static QStringList buildThemeChain(const QString &themeDir, const QString &dataDir) {
  QStringList chain;
  QStringList roots;
  QDir parent(themeDir);
  if (parent.cdUp())
    roots << parent.absolutePath();
  if (!dataDir.isEmpty())
    roots << dataDir + "/plasma/desktoptheme";
  roots << "vendor/oxygen/desktoptheme" << "vendor/libplasma/src/desktoptheme"
        << "oxygen/desktoptheme" << "libplasma/src/desktoptheme";

  auto resolveSibling = [&](const QString &name) -> QString {
    for (const auto &r : roots) {
      QString p = r + "/" + name;
      if (isThemeDir(p))
        return QDir(p).absolutePath();
    }
    return {};
  };

  auto visit = [&](auto &self, const QString &dir) -> void {
    if (dir.isEmpty() || chain.contains(dir))
      return;
    chain << dir;
    for (const auto &fb : readFallbackNames(dir))
      self(self, resolveSibling(fb));
  };

  visit(visit, QDir(themeDir).absolutePath());
  QString baseName = QFileInfo(themeDir).fileName();
  if (baseName.startsWith("breeze"))
    visit(visit, resolveSibling("breeze"));
  visit(visit, resolveSibling("oxygen"));
  return chain;
}

// KSvg's named colours for the Window colour set and normal status, as
// "group key" pairs of the scheme file.
static QString styleSheet(const QString &path) {
  static const struct { const char *name, *group, *key; } roles[] = {
      {"Text", "Window", "ForegroundNormal"}, {"Background", "Window", "BackgroundNormal"},
      {"Highlight", "Selection", "BackgroundNormal"}, {"HighlightedText", "Selection", "ForegroundNormal"},
      {"PositiveText", "Window", "ForegroundPositive"}, {"NeutralText", "Window", "ForegroundNeutral"},
      {"NegativeText", "Window", "ForegroundNegative"}, {"ActiveText", "Window", "ForegroundActive"},
      {"InactiveText", "Window", "ForegroundInactive"}, {"LinkText", "Window", "ForegroundLink"},
      {"VisitedText", "Window", "ForegroundVisited"}};
  static const char *sets[] = {"Button", "View", "Tooltip", "Complementary", "Header"};
  QSettings colors(path, QSettings::IniFormat);
  QString css;
  auto add = [&](const QString &name, const QString &group, const QString &key) {
    auto rgb = colors.value("Colors:" + group + "/" + key).toStringList();
    if (rgb.size() < 3)
      return; // keep the SVG's own colour for a key the scheme lacks
    QColor c(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt());
    css += QString(".ColorScheme-%1{color:%2;}").arg(name, c.name());
  };
  for (auto &r : roles)
    add(r.name, r.group, r.key);
  for (auto set : sets) {
    add(QString(set) + "Text", set, "ForegroundNormal");
    add(QString(set) + "Background", set, "BackgroundNormal");
    add(QString(set) + "Hover", set, "DecorationHover");
    add(QString(set) + "Focus", set, "DecorationFocus");
    add(QString(set) + "HighlightedText", "Selection", "ForegroundNormal");
    add(QString(set) + "PositiveText", set, "ForegroundPositive");
    add(QString(set) + "NeutralText", set, "ForegroundNeutral");
    add(QString(set) + "NegativeText", set, "ForegroundNegative");
    add(QString(set) + "ActiveText", set, "ForegroundActive");
    add(QString(set) + "InactiveText", set, "ForegroundInactive");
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

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  bool solid = false;
  QString dataOverride;
  QStringList pos;
  for (int i = 1; i < argc; ++i) {
    QString arg = QString::fromLocal8Bit(argv[i]);
    if (arg == "--solid") {
      solid = true;
    } else if (arg == "--data-dir" && i + 1 < argc) {
      dataOverride = QString::fromLocal8Bit(argv[++i]);
    } else {
      pos << arg;
    }
  }
  if (pos.size() != 2 && pos.size() != 3) {
    std::cerr << "usage: panel-export [--solid] [--data-dir DIR] PANEL.svg[z]|THEME OUTPUT_DIR [COLORS]\n";
    return 2;
  }
  QString svgPath = pos[0], colorsPath = pos.size() == 3 ? pos[2] : QString();
  QString dataDir = kdeDataDir(dataOverride);
  if (!QFileInfo(svgPath).isFile()) {
    QString themeDir = findThemeDir(svgPath, dataDir);
    if (themeDir.isEmpty()) {
      std::cerr << "panel-export: theme or SVG not found: " << svgPath.toStdString() << "\n";
      return 1;
    }
    QStringList chain = buildThemeChain(themeDir, dataDir);
    QString rel = solid ? "solid/widgets/panel-background" : "widgets/panel-background";
    QString resolvedSvg;
    for (const auto &dir : chain) {
      for (const char *ext : {".svgz", ".svg"}) {
        QString candidate = dir + "/" + rel + ext;
        if (QFileInfo::exists(candidate)) {
          resolvedSvg = candidate;
          break;
        }
      }
      if (!resolvedSvg.isEmpty())
        break;
    }
    if (resolvedSvg.isEmpty()) {
      std::cerr << "panel-export: missing " << rel.toStdString() << ".svg[z] in theme chain\n";
      return 1;
    }
    svgPath = resolvedSvg;
    if (colorsPath.isEmpty()) {
      QString ownColors = chain.first() + "/colors";
      if (QFileInfo::exists(ownColors))
        colorsPath = ownColors;
      if (colorsPath.isEmpty()) {
        QByteArray cs = qgetenv("MAK4_COLOR_SCHEME");
        if (!cs.isEmpty()) {
          QString schemeName = QString::fromLocal8Bit(cs);
          QStringList schemeCandidates;
          if (!dataDir.isEmpty())
            schemeCandidates << dataDir + "/color-schemes/" + schemeName + ".colors";
          schemeCandidates << "vendor/oxygen/color-schemes/" + schemeName + ".colors"
                           << "oxygen/color-schemes/" + schemeName + ".colors";
          for (const auto &c : schemeCandidates) {
            if (QFileInfo::exists(c)) {
              colorsPath = c;
              break;
            }
          }
        }
      }
      if (colorsPath.isEmpty()) {
        for (int i = 1; i < chain.size(); ++i) {
          QString c = chain[i] + "/colors";
          if (QFileInfo::exists(c)) {
            colorsPath = c;
            break;
          }
        }
      }
    }
  }
  QByteArray raw = readSvgBytes(svgPath);
  if (raw.isEmpty())
    return 1;
  auto contents = recolour(raw, !colorsPath.isEmpty() ? styleSheet(colorsPath) : QString());
  QSvgRenderer svg(contents);
  if (!svg.isValid())
    return 1;
  QDir out(pos[1]);
  QDir().mkpath(out.path());
  QFile manifest(out.filePath("pieces.tsv"));
  if (!manifest.open(QIODevice::WriteOnly | QIODevice::Text))
    return 1;
  QTextStream m(&manifest);
  auto rect = [&](const QString &id) { return svg.transformForElement(id).mapRect(svg.boundsOnElement(id)); };
  QStringList sides = {"south", "west", "east", "north"},
              positions = {"center", "top", "bottom", "left", "right", "topleft", "topright", "bottomleft", "bottomright"};
  // FrameSvg::setElementPrefix: a location's prefix when the theme has it, else none.
  auto prefix = [&](const QString &side) { return svg.elementExists(side + "-center") ? side + "-" : QString(); };
  for (const auto &side : sides) {
    QString p = prefix(side), mask = svg.elementExists("mask-" + p + "center") ? "mask-" + p : QString("mask-");
    bool compose = svg.elementExists(p + "hint-compose-over-border") && svg.elementExists(mask + "center");
    // Tiled borders are rendered at their whole section size (paintBorder), so only the
    // centre tiles; it repeats at its natural size.
    bool tile = svg.elementExists("hint-tile-center") || svg.elementExists(p + "hint-tile-center");
    m << "frame\t" << side << "\t" << int(compose) << "\n";
    if (tile)
      m << "tile\t" << side << "\t1\n";
    for (auto [source, name] : {std::pair{p, side + "-"}, std::pair{mask, "mask-" + side + "-"}})
      for (const auto &posName : positions) {
        QString id = name + posName, from = source + posName;
        bool corner = (posName.startsWith("top") || posName.startsWith("bottom")) && posName != "top" && posName != "bottom", mirror = false;
        // FrameSvg skips an absent corner. A theme that draws a corner but has no mask for it
        // (e.g., Oxygen's mask-north-bottomright) would cut the blur and the composed fill out of a
        // floating panel's corner, so that mask is its opposite corner mirrored left to right.
        if (!svg.elementExists(from) && corner && name.startsWith("mask-") && svg.elementExists(p + posName)) {
          QString opposite = posName.endsWith("left") ? QString(posName).replace("left", "right") : QString(posName).replace("right", "left");
          if (svg.elementExists(source + opposite)) {
            from = source + opposite;
            mirror = true;
          }
        }
        if (!svg.elementExists(from)) {
          if (corner)
            continue;
          std::cerr << "Missing " << from.toStdString() << "\n";
          return 1;
        }
        auto bounds = rect(from);
        int w = qRound(bounds.width() * 2), h = qRound(bounds.height() * 2);
        if (posName == "center" && !tile)
          w = h = 1024;
        else if (posName == "top" || posName == "bottom")
          w = 1024;
        else if (posName == "left" || posName == "right")
          h = 1024;
        QImage image(qMax(w, 1), qMax(h, 1), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        svg.render(&painter, from, QRectF(0, 0, image.width(), image.height()));
        painter.end();
        if (mirror)
          image = image.flipped(Qt::Horizontal);
        if (!image.save(out.filePath(id + ".png")))
          return 1;
        m << id << "\t" << bounds.width() << "\t" << bounds.height() << "\n";
      }
  }
  // KWin panel shadow tiles (PanelShadows: shadow-top ... shadow-topleft), at their natural size;
  // KWin places them around the panel by the enabled borders, it does not stretch a whole frame.
  for (const auto &posName : positions) {
    if (posName == "center")
      continue;
    QString id = "shadow-" + posName;
    if (!svg.elementExists(id)) {
      std::cerr << "Missing " << id.toStdString() << "\n";
      return 1;
    }
    auto bounds = rect(id);
    QImage image(qRound(bounds.width() * 2), qRound(bounds.height() * 2), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    svg.render(&painter, id, QRectF(0, 0, image.width(), image.height()));
    painter.end();
    if (!image.save(out.filePath(id + ".png")))
      return 1;
    m << id << "\t" << bounds.width() << "\t" << bounds.height() << "\n";
  }
  // KSvg FrameSvgPrivate::updateSizes: a prefix's hint-SIDE-margin when present, otherwise
  // the size of its SIDE border element, and hint-SIDE-inset or -1. Directions without their
  // own elements use the unprefixed ones. "thick" is Plasma's thick-panel set.
  for (const auto &name : sides + QStringList{"thick", "shadow"}) {
    QString p = sides.contains(name) ? prefix(name) : name + "-";
    auto size = [&](const QString &edge, bool vertical, bool inset) {
      QStringList ids = inset ? QStringList{p + "hint-" + edge + "-inset"}
                              : QStringList{p + "hint-" + edge + "-margin", p + edge};
      for (auto &id : ids)
        if (svg.elementExists(id)) {
          auto r = rect(id);
          return vertical ? r.height() : r.width();
        }
      return inset ? -1.0 : 0.0;
    };
    m << "margins\t" << name << "\t" << size("left", false, false) << "\t" << size("top", true, false) << "\t"
      << size("right", false, false) << "\t" << size("bottom", true, false) << "\n";
    m << "insets\t" << name << "\t" << size("left", false, true) << "\t" << size("top", true, true) << "\t"
      << size("right", false, true) << "\t" << size("bottom", true, true) << "\n";
  }
  std::cout << "Exported four directional frames, their masks and shadows.\n";
}
