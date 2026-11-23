// Extracts a Plasma theme's FrameSvg pieces using QtSvg.
// usage: panel-export [--solid] [--data-dir DIR] PANEL.svg[z]|THEME OUTPUT_DIR [COLORS]
#include "kde-svg.hpp"
#include <iostream>

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  bool solid = false;
  QString dataOverride;
  QStringList pos;
  for (int i = 1; i < argc; ++i) {
    QString arg = QString::fromLocal8Bit(argv[i]);
    if (arg == "--solid")
      solid = true;
    else if (arg == "--data-dir" && i + 1 < argc)
      dataOverride = QString::fromLocal8Bit(argv[++i]);
    else
      pos << arg;
  }
  if (pos.size() != 2 && pos.size() != 3) {
    std::cerr << "usage: panel-export [--solid] [--data-dir DIR] PANEL.svg[z]|THEME OUTPUT_DIR [COLORS]\n";
    return 2;
  }
  QString svgPath, colorsPath = pos.size() == 3 ? pos[2] : QString(), err;
  QString rel = solid ? "solid/widgets/panel-background" : "widgets/panel-background";
  if (!resolveThemeSvg(pos[0], rel, kdeDataDir(dataOverride), svgPath, colorsPath, &err)) {
    std::cerr << "panel-export: " << err.toStdString() << "\n";
    return 1;
  }
  QSvgRenderer svg(loadRecolouredSvg(svgPath, colorsPath));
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
  auto prefix = [&](const QString &side) { return svg.elementExists(side + "-center") ? side + "-" : QString(); };
  for (const auto &side : sides) {
    QString p = prefix(side), mask = svg.elementExists("mask-" + p + "center") ? "mask-" + p : QString("mask-");
    bool compose = svg.elementExists(p + "hint-compose-over-border") && svg.elementExists(mask + "center");
    bool tile = svg.elementExists("hint-tile-center") || svg.elementExists(p + "hint-tile-center");
    m << "frame\t" << side << "\t" << int(compose) << "\n";
    if (tile)
      m << "tile\t" << side << "\t1\n";
    for (auto [source, name] : {std::pair{p, side + "-"}, std::pair{mask, "mask-" + side + "-"}})
      for (const auto &posName : positions) {
        QString id = name + posName, from = source + posName;
        bool corner = (posName.startsWith("top") || posName.startsWith("bottom")) && posName != "top" && posName != "bottom", mirror = false;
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
        if (!renderSvgElement(svg, from, w, h, out.filePath(id + ".png"), mirror))
          return 1;
        m << id << "\t" << bounds.width() << "\t" << bounds.height() << "\n";
      }
  }
  for (const auto &posName : positions) {
    if (posName == "center")
      continue;
    QString id = "shadow-" + posName;
    if (!svg.elementExists(id)) {
      std::cerr << "Missing " << id.toStdString() << "\n";
      return 1;
    }
    auto bounds = rect(id);
    if (!renderSvgElement(svg, id, qRound(bounds.width() * 2), qRound(bounds.height() * 2), out.filePath(id + ".png")))
      return 1;
    m << id << "\t" << bounds.width() << "\t" << bounds.height() << "\n";
  }
  for (const auto &name : sides + QStringList{"thick", "shadow"}) {
    QString p = sides.contains(name) ? prefix(name) : name + "-";
    auto size = [&](const QString &edge, bool vertical, bool inset) {
      QStringList ids = inset ? QStringList{p + "hint-" + edge + "-inset"} : QStringList{p + "hint-" + edge + "-margin", p + edge};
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
