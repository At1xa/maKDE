// Shared KDE Plasma/Aurorae SVG loading, KColorScheme recolouring, and QtSvg rendering.
#pragma once
#include <QBuffer>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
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

static inline QByteArray readSvgBytes(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
    return {};
  QByteArray raw = file.readAll();
  if (raw.size() < 2 || (unsigned char)raw[0] != 0x1f || (unsigned char)raw[1] != 0x8b)
    return raw;
  static void *libz = dlopen("/usr/lib/libz.1.dylib", RTLD_LAZY);
  static auto p_open = libz ? (void *(*)(const char *, const char *))dlsym(libz, "gzopen") : nullptr;
  static auto p_read = libz ? (int (*)(void *, void *, unsigned))dlsym(libz, "gzread") : nullptr;
  static auto p_eof = libz ? (int (*)(void *))dlsym(libz, "gzeof") : nullptr;
  static auto p_err = libz ? (const char *(*)(void *, int *))dlsym(libz, "gzerror") : nullptr;
  static auto p_close = libz ? (int (*)(void *))dlsym(libz, "gzclose") : nullptr;
  if (!p_open || !p_read || !p_close)
    return {};
  void *gz = p_open(QFile::encodeName(path).constData(), "rb");
  if (!gz)
    return {};
  QByteArray out;
  char buf[65536];
  int n, err = 0;
  while ((n = p_read(gz, buf, sizeof(buf))) > 0)
    out.append(buf, n);
  if (n < 0 || (p_eof && !p_eof(gz)))
    err = -1;
  if (!err && p_err)
    p_err(gz, &err);
  if (p_close(gz) != 0 || err != 0)
    return {};
  return out;
}

static inline QString kdeDataDir(const QString &overrideDir) {
  if (!overrideDir.isEmpty())
    return overrideDir;
  for (auto [var, suffix] : {std::pair{"MAK4_DATA_DIR", ""}, std::pair{"XDG_DATA_HOME", "/mak4"}, std::pair{"HOME", "/.local/share/mak4"}}) {
    QByteArray v = qgetenv(var);
    if (!v.isEmpty())
      return QString::fromLocal8Bit(v) + suffix;
  }
  return {};
}

static inline bool isThemeDir(const QString &dir) {
  return QFileInfo(dir).isDir() && (QFileInfo(dir + "/widgets").isDir() || QFileInfo(dir + "/solid").isDir() ||
                                    QFileInfo::exists(dir + "/colors") || QFileInfo::exists(dir + "/plasmarc"));
}

static inline QStringList themeSearchRoots(const QString &dataDir, const QString &first = {}) {
  QStringList roots;
  if (!first.isEmpty())
    roots << first;
  if (!dataDir.isEmpty())
    roots << dataDir + "/plasma/desktoptheme";
  return roots << "vendor/oxygen/desktoptheme" << "vendor/libplasma/src/desktoptheme"
               << "oxygen/desktoptheme" << "libplasma/src/desktoptheme";
}

static inline QString findThemeDir(const QString &nameOrDir, const QString &dataDir) {
  if (QFileInfo(nameOrDir).isDir())
    return QDir(nameOrDir).absolutePath();
  for (const auto &root : themeSearchRoots(dataDir)) {
    QString c = root + "/" + nameOrDir;
    if (isThemeDir(c))
      return QDir(c).absolutePath();
  }
  return {};
}

static inline QStringList readFallbackNames(const QString &themeDir) {
  QStringList out;
  auto addStr = [&](const QString &v) {
    for (const auto &part : v.split(',', Qt::SkipEmptyParts)) {
      QString t = part.trimmed();
      if (!t.isEmpty() && !out.contains(t))
        out << t;
    }
  };
  auto addJson = [&](const QJsonValue &val) {
    if (val.isString())
      addStr(val.toString());
    else if (val.isArray())
      for (const auto &el : val.toArray())
        if (el.isString())
          addStr(el.toString());
  };
  if (QFileInfo::exists(themeDir + "/plasmarc"))
    addStr(QSettings(themeDir + "/plasmarc", QSettings::IniFormat).value("Settings/FallbackTheme").toString());
  for (const char *meta : {"metadata.json", "metadata.json.cmake"}) {
    QFile f(themeDir + "/" + meta);
    if (f.open(QIODevice::ReadOnly)) {
      QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object(), kp = obj.value("KPlugin").toObject();
      for (const char *k : {"X-Plasma-FallbackTheme", "Inherits"}) {
        addJson(obj.value(k));
        addJson(kp.value(k));
      }
    }
  }
  if (QFileInfo::exists(themeDir + "/metadata.desktop")) {
    QSettings md(themeDir + "/metadata.desktop", QSettings::IniFormat);
    addStr(md.value("Desktop Entry/X-Plasma-FallbackTheme").toString());
    addStr(md.value("Desktop Entry/Inherits").toString());
  }
  return out;
}

static inline QStringList buildThemeChain(const QString &themeDir, const QString &dataDir) {
  QDir parent(themeDir);
  QStringList roots = themeSearchRoots(dataDir, parent.cdUp() ? parent.absolutePath() : QString()), chain;
  auto resolve = [&](const QString &name) -> QString {
    for (const auto &r : roots)
      if (isThemeDir(r + "/" + name))
        return QDir(r + "/" + name).absolutePath();
    return {};
  };
  auto visit = [&](auto &self, const QString &dir) -> void {
    if (dir.isEmpty() || chain.contains(dir))
      return;
    chain << dir;
    for (const auto &fb : readFallbackNames(dir))
      self(self, resolve(fb));
  };
  visit(visit, QDir(themeDir).absolutePath());
  if (QFileInfo(themeDir).fileName().startsWith("breeze"))
    visit(visit, resolve("breeze"));
  visit(visit, resolve("oxygen"));
  return chain;
}

static inline QString kdeStyleSheet(const QString &path, bool fullSets = true) {
  static const struct { const char *name, *group, *key; } base[] = {
      {"Text", "Window", "ForegroundNormal"}, {"Background", "Window", "BackgroundNormal"},
      {"Highlight", "Selection", "BackgroundNormal"}, {"HighlightedText", "Selection", "ForegroundNormal"},
      {"PositiveText", "Window", "ForegroundPositive"}, {"NeutralText", "Window", "ForegroundNeutral"},
      {"NegativeText", "Window", "ForegroundNegative"}, {"ActiveText", "Window", "ForegroundActive"},
      {"InactiveText", "Window", "ForegroundInactive"}, {"LinkText", "Window", "ForegroundLink"},
      {"VisitedText", "Window", "ForegroundVisited"}};
  static const struct { const char *suffix, *key; bool sel; } setRoles[] = {
      {"Text", "ForegroundNormal", false}, {"Background", "BackgroundNormal", false},
      {"Hover", "DecorationHover", false}, {"Focus", "DecorationFocus", false},
      {"HighlightedText", "ForegroundNormal", true}, {"PositiveText", "ForegroundPositive", false},
      {"NeutralText", "ForegroundNeutral", false}, {"NegativeText", "ForegroundNegative", false},
      {"ActiveText", "ForegroundActive", false}, {"InactiveText", "ForegroundInactive", false}};
  QSettings colors(path, QSettings::IniFormat);
  QString css;
  auto add = [&](const QString &name, const QString &group, const QString &key) {
    auto rgb = colors.value("Colors:" + group + "/" + key).toStringList();
    if (rgb.size() >= 3)
      css += QString(".ColorScheme-%1{color:%2;}").arg(name, QColor(rgb[0].toInt(), rgb[1].toInt(), rgb[2].toInt()).name());
  };
  int limit = fullSets ? int(sizeof(base) / sizeof(base[0])) : 7;
  for (int i = 0; i < limit; ++i)
    add(base[i].name, base[i].group, base[i].key);
  if (fullSets)
    for (auto set : {"Button", "View", "Tooltip", "Complementary", "Header"})
      for (auto &r : setRoles)
        add(QString(set) + r.suffix, r.sel ? "Selection" : set, r.key);
  return css;
}

static inline QByteArray recolourSvg(const QByteArray &contents, const QString &css) {
  if (css.isEmpty() || !contents.contains("current-color-scheme"))
    return contents;
  QByteArray out;
  QBuffer buf(&out);
  buf.open(QIODevice::WriteOnly);
  QXmlStreamReader r(contents);
  QXmlStreamWriter w(&buf);
  while (!r.atEnd()) {
    if (r.readNext() == QXmlStreamReader::StartElement && r.qualifiedName() == QLatin1String("style") &&
        r.attributes().value(QLatin1String("id")) == QLatin1String("current-color-scheme")) {
      w.writeStartElement(QLatin1String("style"));
      w.writeAttributes(r.attributes());
      w.writeCharacters(css);
      w.writeEndElement();
      while (!r.atEnd() && r.tokenType() != QXmlStreamReader::EndElement)
        r.readNext();
      if (r.tokenType() != QXmlStreamReader::EndElement)
        return {};
    } else if (r.tokenType() != QXmlStreamReader::Invalid) {
      w.writeCurrentToken(r);
    }
  }
  return r.hasError() ? QByteArray() : out;
}

static inline QByteArray loadRecolouredSvg(const QString &path, const QString &colorsPath, bool fullSets = true) {
  QByteArray raw = readSvgBytes(path);
  return raw.isEmpty() ? QByteArray() : recolourSvg(raw, !colorsPath.isEmpty() ? kdeStyleSheet(colorsPath, fullSets) : QString());
}

static inline bool resolveThemeSvg(const QString &input, const QString &relPath, const QString &dataDir,
                                   QString &svgOut, QString &colorsOut, QString *errOut = nullptr) {
  if (QFileInfo(input).isFile()) {
    svgOut = input;
    return true;
  }
  QString themeDir = findThemeDir(input, dataDir);
  if (themeDir.isEmpty()) {
    if (errOut)
      *errOut = "theme or SVG not found: " + input;
    return false;
  }
  QStringList chain = buildThemeChain(themeDir, dataDir);
  for (const auto &dir : chain)
    for (const char *ext : {".svgz", ".svg"})
      if (QFileInfo::exists(dir + "/" + relPath + ext)) {
        svgOut = dir + "/" + relPath + ext;
        goto found_svg;
      }
  if (errOut)
    *errOut = "missing " + relPath + ".svg[z] in theme chain";
  return false;
found_svg:
  if (!colorsOut.isEmpty())
    return true;
  if (QFileInfo::exists(chain.first() + "/colors")) {
    colorsOut = chain.first() + "/colors";
    return true;
  }
  if (QByteArray cs = qgetenv("MAK4_COLOR_SCHEME"); !cs.isEmpty()) {
    QString s = QString::fromLocal8Bit(cs);
    QStringList cands;
    if (!dataDir.isEmpty())
      cands << dataDir + "/color-schemes/" + s + ".colors";
    cands << "vendor/oxygen/color-schemes/" + s + ".colors" << "oxygen/color-schemes/" + s + ".colors";
    for (const auto &c : cands)
      if (QFileInfo::exists(c)) {
        colorsOut = c;
        return true;
      }
  }
  for (int i = 1; i < chain.size(); ++i)
    if (QFileInfo::exists(chain[i] + "/colors")) {
      colorsOut = chain[i] + "/colors";
      break;
    }
  return true;
}

static inline bool renderSvgElement(QSvgRenderer &svg, const QString &id, int w, int h, const QString &outPath,
                                    bool mirrorH = false, const QRectF *target = nullptr) {
  QImage image(qMax(1, w), qMax(1, h), QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);
  QPainter p(&image);
  p.setRenderHint(QPainter::Antialiasing);
  svg.render(&p, id, target ? *target : QRectF(0, 0, image.width(), image.height()));
  p.end();
  if (mirrorH)
    image = image.flipped(Qt::Horizontal);
  return image.save(outPath);
}
