// Extracts a Plasma theme's FrameSvg pieces using the same SVG engine as KDE (QtSvg).
// usage: panel-export PANEL.svg OUTPUT_DIR [COLORS]
// COLORS, a KColorScheme file, recolours the SVG's current-color-scheme stylesheet as
// KSvg does (ImageSetPrivate::svgStyleSheet, SharedSvgRenderer::load).
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QPainter>
#include <QSettings>
#include <QSvgRenderer>
#include <QTextStream>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <iostream>

// KSvg's named colours for the Window colour set and normal status, as
// "group key" pairs of the scheme file.
static QString styleSheet(const QString &path) {
  static const struct { const char *name, *group, *key; } roles[] = {
      {"Text", "Window", "ForegroundNormal"}, {"Background", "Window", "BackgroundNormal"},
      {"Highlight", "Selection", "BackgroundNormal"}, {"HighlightedText", "Selection", "ForegroundNormal"},
      {"PositiveText", "Window", "ForegroundPositive"}, {"NeutralText", "Window", "ForegroundNeutral"},
      {"NegativeText", "Window", "ForegroundNegative"}};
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
      while (reader.tokenType() != QXmlStreamReader::EndElement)
        reader.readNext();
    } else if (reader.tokenType() != QXmlStreamReader::Invalid) {
      writer.writeCurrentToken(reader);
    }
  }
  return out;
}

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  if (argc != 3 && argc != 4) {
    std::cerr << "usage: panel-export PANEL.svg OUTPUT_DIR [COLORS]\n";
    return 2;
  }
  QFile file(QString::fromLocal8Bit(argv[1]));
  if (!file.open(QIODevice::ReadOnly))
    return 1;
  auto contents = recolour(file.readAll(), argc == 4 ? styleSheet(QString::fromLocal8Bit(argv[3])) : QString());
  QSvgRenderer svg(contents);
  if (!svg.isValid())
    return 1;
  QDir out(QString::fromLocal8Bit(argv[2]));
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
      for (const auto &pos : positions) {
        QString id = name + pos, from = source + pos;
        bool corner = (pos.startsWith("top") || pos.startsWith("bottom")) && pos != "top" && pos != "bottom", mirror = false;
        // FrameSvg skips an absent corner. A theme that draws a corner but has no mask for it
        // (Oxygen's mask-north-bottomright) would cut the blur and the composed fill out of a
        // floating panel's corner, so that mask is its opposite corner mirrored left to right;
        // Oxygen's present mask corners are mirror images to within two levels.
        if (!svg.elementExists(from) && corner && name.startsWith("mask-") && svg.elementExists(p + pos)) {
          QString opposite = pos.endsWith("left") ? QString(pos).replace("left", "right") : QString(pos).replace("right", "left");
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
        if (pos == "center" && !tile)
          w = h = 1024;
        else if (pos == "top" || pos == "bottom")
          w = 1024;
        else if (pos == "left" || pos == "right")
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
  for (const auto &pos : positions) {
    if (pos == "center")
      continue;
    QString id = "shadow-" + pos;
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
