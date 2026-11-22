// Plasma task FrameSvg pieces, rendered by QtSvg. Runtime drawing uses no Qt.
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
#include <cmath>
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
      return;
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

// KSvg 6.32 frame rendering, ported for exact pre-rendered task frames.
static qreal closestDistance(qreal to, qreal from) {
  qreal a = to - from;
  if (qFuzzyCompare(to, from))
    return 0;
  else if (to > from) {
    qreal b = to - from - 1;
    return (qAbs(a) > qAbs(b)) ? b : a;
  } else {
    qreal b = 1 + to - from;
    return (qAbs(a) > qAbs(b)) ? b : a;
  }
}

static QRectF makeUniform(const QRectF &orig, const QRectF &dst) {
  if (qFuzzyIsNull(orig.x()) || qFuzzyIsNull(orig.y()))
    return dst;
  QRectF res(dst);
  qreal div_w = dst.width() / orig.width(), div_h = dst.height() / orig.height();
  qreal div_x = dst.x() / orig.x(), div_y = dst.y() / orig.y();
  if (!qFuzzyIsNull(div_x) && !qFuzzyCompare(div_w, div_x)) {
    qreal rem_orig = orig.x() - floor(orig.x()), rem_dst = dst.x() - floor(dst.x());
    qreal offset = closestDistance(rem_dst, rem_orig);
    res.translate(offset + offset * div_w, 0);
    res.setWidth(res.width() + offset);
  }
  if (!qFuzzyIsNull(div_y) && !qFuzzyCompare(div_h, div_y)) {
    qreal rem_orig = orig.y() - floor(orig.y()), rem_dst = dst.y() - floor(dst.y());
    qreal offset = closestDistance(rem_dst, rem_orig);
    res.translate(0, offset + offset * div_h);
    res.setHeight(res.height() + offset);
  }
  return res;
}

static void svgPaint(QSvgRenderer &svg, QPainter &p, const QRectF &rect, const QString &id) {
  QSize size = rect.size().toSize();
  if (size.isEmpty())
    return;
  QImage image(size, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);
  QPainter render(&image);
  svg.render(&render, id, makeUniform(svg.boundsOnElement(id), QRectF(QPointF(0, 0), size)));
  render.end();
  p.drawImage(rect, image, QRectF(QPointF(0, 0), image.size()));
}

static QImage frameImage(QSvgRenderer &svg, const QString &prefix, double w, double h, double scale) {
  auto natural = [&](const QString &id) { return svg.elementExists(id) ? svg.boundsOnElement(id).size() : QSizeF(); };
  const double left = natural(prefix + "-left").width(), right = natural(prefix + "-right").width();
  const double top = natural(prefix + "-top").height(), bottom = natural(prefix + "-bottom").height();
  const QSizeF full(w * scale, h * scale);
  QImage out(QSize(std::ceil(full.width()), std::ceil(full.height())), QImage::Format_ARGB32_Premultiplied);
  out.fill(Qt::transparent);
  QPainter p(&out);
  p.setCompositionMode(QPainter::CompositionMode_Source);
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  QRectF content(QPointF(0, 0), QSizeF(full.width() - left * scale - right * scale, full.height() - top * scale - bottom * scale));
  if (svg.elementExists(prefix + "-left"))
    content.translate(left * scale, 0);
  if (svg.elementExists(prefix + "-top"))
    content.translate(0, top * scale);
  if (!content.isEmpty())
    svgPaint(svg, p, content, prefix + "-center");
  auto section = [&](const QString &part) -> QRectF {
    if (part == "top")
      return QRectF(QPointF(content.left(), 0), QSizeF(content.width(), content.top()));
    if (part == "bottom")
      return QRectF(QPointF(content.left(), content.bottom()), QSizeF(content.width(), full.height() - content.bottom()));
    if (part == "left")
      return QRectF(QPointF(0, content.top()), QSizeF(content.left(), content.height()));
    if (part == "right")
      return QRectF(QPointF(content.right(), content.top()), QSizeF(full.width() - content.right(), content.height()));
    if (part == "topleft")
      return QRectF(QPointF(0, 0), QSizeF(content.left(), content.top()));
    if (part == "topright")
      return QRectF(QPointF(content.right(), 0), QSizeF(full.width() - content.right(), content.top()));
    if (part == "bottomleft")
      return QRectF(QPointF(0, content.bottom()), QSizeF(content.left(), full.height() - content.bottom()));
    return QRectF(QPointF(content.right(), content.bottom()), QSizeF(full.width() - content.right(), full.height() - content.bottom()));
  };
  for (const char *corner : {"topleft", "topright", "bottomleft", "bottomright"}) {
    QString id = prefix + "-" + corner;
    if (!svg.elementExists(id))
      continue;
    QRectF r = section(corner);
    r.setTopLeft(r.topLeft().toPoint());
    r.setSize(QSizeF(std::ceil(r.width()), std::ceil(r.height())));
    svgPaint(svg, p, r.toRect(), id);
  }
  const bool stretch = svg.elementExists("hint-stretch-borders") || svg.elementExists(prefix + "-hint-stretch-borders");
  for (const char *side : {"left", "right", "top", "bottom"}) {
    QString id = prefix + "-" + side;
    QRectF r = section(side);
    if (!svg.elementExists(id) || r.isEmpty())
      continue;
    if (stretch) {
      svgPaint(svg, p, r, id);
    } else {
      QSizeF ns = natural(id) * scale;
      QSize grown(qMax(1, int(std::ceil(ns.width()))), qMax(1, int(std::ceil(ns.height()))));
      QPixmap px(grown);
      px.fill(Qt::transparent);
      QPainter sp(&px);
      sp.setCompositionMode(QPainter::CompositionMode_Source);
      svg.render(&sp, id, QRect(QPoint(0, 0), grown));
      sp.end();
      QRectF tr = r;
      tr.setTopLeft(tr.topLeft().toPoint());
      tr.setSize(QSizeF(std::ceil(tr.width()), std::ceil(tr.height())));
      p.drawTiledPixmap(tr, px);
    }
  }
  p.end();
  return out;
}

static bool resolveTasksInput(const QString &input, const QString &dataDir,
                              QString &svgOut, QString &colorsOut) {
  if (QFileInfo(input).isFile()) {
    svgOut = input;
    return true;
  }
  QString themeDir = findThemeDir(input, dataDir);
  if (themeDir.isEmpty())
    return false;
  QStringList chain = buildThemeChain(themeDir, dataDir);
  for (const auto &dir : chain) {
    for (const char *ext : {".svgz", ".svg"}) {
      QString candidate = dir + "/widgets/tasks" + ext;
      if (QFileInfo::exists(candidate)) {
        svgOut = candidate;
        break;
      }
    }
    if (!svgOut.isEmpty())
      break;
  }
  if (svgOut.isEmpty())
    return false;
  if (colorsOut.isEmpty()) {
    QString ownColors = chain.first() + "/colors";
    if (QFileInfo::exists(ownColors))
      colorsOut = ownColors;
    if (colorsOut.isEmpty()) {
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
            colorsOut = c;
            break;
          }
        }
      }
    }
    if (colorsOut.isEmpty()) {
      for (int i = 1; i < chain.size(); ++i) {
        QString c = chain[i] + "/colors";
        if (QFileInfo::exists(c)) {
          colorsOut = c;
          break;
        }
      }
    }
  }
  return true;
}

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  bool framesMode = false;
  QString dataOverride, colorsOverride;
  QStringList pos;
  for (int i = 1; i < argc; ++i) {
    QString arg = QString::fromLocal8Bit(argv[i]);
    if (arg == "--frames") {
      framesMode = true;
    } else if (arg == "--data-dir" && i + 1 < argc) {
      dataOverride = QString::fromLocal8Bit(argv[++i]);
    } else if (arg == "--colors" && i + 1 < argc) {
      colorsOverride = QString::fromLocal8Bit(argv[++i]);
    } else {
      pos << arg;
    }
  }
  QString dataDir = kdeDataDir(dataOverride);
  if (framesMode) {
    if (pos.size() != 4 && pos.size() != 5) {
      std::cerr << "usage: tasks-export --frames SVG|THEME OUTPUT HMIN HMAX [COLORS]\n";
      return 2;
    }
    QString svgPath, colorsPath = !colorsOverride.isEmpty() ? colorsOverride : (pos.size() == 5 ? pos[4] : QString());
    if (!resolveTasksInput(pos[0], dataDir, svgPath, colorsPath))
      return 1;
    QByteArray raw = readSvgBytes(svgPath);
    if (raw.isEmpty())
      return 1;
    QByteArray contents = recolour(raw, !colorsPath.isEmpty() ? styleSheet(colorsPath) : QString());
    QSvgRenderer svg(contents);
    if (!svg.isValid())
      return 1;
    if (svg.elementExists("hint-tile-center"))
      return 1;
    QDir out(pos[1]);
    out.mkpath("frames");
    int from = pos[2].toInt(), to = pos[3].toInt(), count = 0;
    for (const auto &edge : QStringList{"", "north-", "south-"})
      for (const auto &state : QStringList{"normal", "focus", "minimized", "hover", "attention"}) {
        QString prefix = edge + state;
        if (!svg.elementExists(prefix + "-center"))
          continue;
        if (svg.elementExists(prefix + "-hint-compose-over-border"))
          return 1;
        QString normal = edge + "normal";
        auto margin = [&](const QString &e) {
          QString hint = normal + "-hint-" + e + "-margin", id = svg.elementExists(hint) ? hint : normal + "-" + e;
          return svg.boundsOnElement(id).width();
        };
        for (int h = from; h <= to; h++)
          for (int scale : {1, 2}) {
            double w = h + margin("left") + margin("right");
            QImage image = frameImage(svg, prefix, w, h, scale);
            if (!image.save(out.filePath(QString("frames/%1-%2x%3@%4.png").arg(prefix).arg(w).arg(h).arg(scale))))
              return 1;
            ++count;
          }
      }
    std::cout << "Rendered " << count << " exact KSvg task frames.\n";
    return 0;
  }
  if (pos.size() != 2 && pos.size() != 3) {
    std::cerr << "usage: tasks-export SVG|THEME OUTPUT_DIRECTORY [COLORS]\n";
    return 2;
  }
  QString svgPath, colorsPath = !colorsOverride.isEmpty() ? colorsOverride : (pos.size() == 3 ? pos[2] : QString());
  if (!resolveTasksInput(pos[0], dataDir, svgPath, colorsPath))
    return 1;
  QByteArray raw = readSvgBytes(svgPath);
  if (raw.isEmpty())
    return 1;
  QByteArray contents = recolour(raw, !colorsPath.isEmpty() ? styleSheet(colorsPath) : QString());
  QSvgRenderer svg(contents);
  if (!svg.isValid())
    return 1;
  QDir out(pos[1]);
  QDir().mkpath(out.path());
  QFile manifest(out.filePath("pieces.tsv"));
  if (!manifest.open(QIODevice::WriteOnly | QIODevice::Text))
    return 1;
  QTextStream m(&manifest);
  const QStringList positions = {"center", "top", "bottom", "left", "right", "topleft", "topright", "bottomleft", "bottomright"};
  for (const auto &edge : QStringList{"", "north-", "south-"})
    for (const auto &state : QStringList{"normal", "focus", "minimized", "hover", "attention", "launcher-hover", "normal-hover", "focus-hover", "minimized-hover", "attention-hover"}) {
      QString prefix = edge + state;
      if (!svg.elementExists(prefix + "-center"))
        continue;
      if (svg.elementExists("hint-tile-center") || svg.elementExists(prefix + "-hint-tile-center") || svg.elementExists(prefix + "-hint-compose-over-border"))
        return 1;
      m << "frame\t" << prefix << "\t0\n";
      for (const auto &part : positions) {
        QString id = prefix + "-" + part;
        if (!svg.elementExists(id)) {
          std::cerr << "Missing " << id.toStdString() << "\n";
          return 1;
        }
        auto bounds = svg.transformForElement(id).mapRect(svg.boundsOnElement(id));
        QImage image(qMax(1, qRound(bounds.width() * 2)), qMax(1, qRound(bounds.height() * 2)), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        svg.render(&painter, id, QRectF(0, 0, image.width(), image.height()));
        painter.end();
        if (!image.save(out.filePath(id + ".png")))
          return 1;
        m << id << "\t" << bounds.width() << "\t" << bounds.height() << "\n";
      }
      auto margin = [&](const QString &edgeName, bool vertical) {
        QString hint = prefix + "-hint-" + edgeName + "-margin", id = svg.elementExists(hint) ? hint : prefix + "-" + edgeName;
        auto b = svg.transformForElement(id).mapRect(svg.boundsOnElement(id));
        return vertical ? b.height() : b.width();
      };
      m << "margins\t" << prefix << "\t" << margin("left", false) << "\t" << margin("top", true) << "\t" << margin("right", false) << "\t" << margin("bottom", true) << "\n";
    }
  std::cout << "Exported horizontal task frames and fixed margins.\n";
}
