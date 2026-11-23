// Plasma task FrameSvg pieces, rendered by QtSvg. Runtime drawing uses no Qt.
#include "../dock/kde-svg.hpp"
#include <cmath>
#include <iostream>

// KSvg 6.32 frame rendering, ported for exact pre-rendered task frames.
static qreal closestDistance(qreal to, qreal from) {
  if (qFuzzyCompare(to, from))
    return 0;
  qreal a = to - from, b = (to > from) ? a - 1 : a + 1;
  return qAbs(a) > qAbs(b) ? b : a;
}

static QRectF makeUniform(const QRectF &orig, const QRectF &dst) {
  if (qFuzzyIsNull(orig.x()) || qFuzzyIsNull(orig.y()))
    return dst;
  QRectF res(dst);
  qreal dw = dst.width() / orig.width(), dh = dst.height() / orig.height();
  if (qreal dx = dst.x() / orig.x(); !qFuzzyIsNull(dx) && !qFuzzyCompare(dw, dx)) {
    qreal off = closestDistance(dst.x() - floor(dst.x()), orig.x() - floor(orig.x()));
    res.translate(off + off * dw, 0);
    res.setWidth(res.width() + off);
  }
  if (qreal dy = dst.y() / orig.y(); !qFuzzyIsNull(dy) && !qFuzzyCompare(dh, dy)) {
    qreal off = closestDistance(dst.y() - floor(dst.y()), orig.y() - floor(orig.y()));
    res.translate(0, off + off * dh);
    res.setHeight(res.height() + off);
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
  auto nat = [&](const QString &id) { return svg.elementExists(id) ? svg.boundsOnElement(id).size() : QSizeF(); };
  const double l = nat(prefix + "-left").width(), r = nat(prefix + "-right").width(),
               t = nat(prefix + "-top").height(), b = nat(prefix + "-bottom").height();
  const QSizeF full(w * scale, h * scale);
  QImage out(QSize(std::ceil(full.width()), std::ceil(full.height())), QImage::Format_ARGB32_Premultiplied);
  out.fill(Qt::transparent);
  QPainter p(&out);
  p.setCompositionMode(QPainter::CompositionMode_Source);
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  QRectF c(QPointF(svg.elementExists(prefix + "-left") ? l * scale : 0, svg.elementExists(prefix + "-top") ? t * scale : 0),
           QSizeF(full.width() - (l + r) * scale, full.height() - (t + b) * scale));
  if (!c.isEmpty())
    svgPaint(svg, p, c, prefix + "-center");
  auto section = [&](const char *part) -> QRectF {
    if (!strcmp(part, "top")) return {c.left(), 0, c.width(), c.top()};
    if (!strcmp(part, "bottom")) return {c.left(), c.bottom(), c.width(), full.height() - c.bottom()};
    if (!strcmp(part, "left")) return {0, c.top(), c.left(), c.height()};
    if (!strcmp(part, "right")) return {c.right(), c.top(), full.width() - c.right(), c.height()};
    if (!strcmp(part, "topleft")) return {0, 0, c.left(), c.top()};
    if (!strcmp(part, "topright")) return {c.right(), 0, full.width() - c.right(), c.top()};
    if (!strcmp(part, "bottomleft")) return {0, c.bottom(), c.left(), full.height() - c.bottom()};
    return {c.right(), c.bottom(), full.width() - c.right(), full.height() - c.bottom()};
  };
  auto snap = [](QRectF rc) {
    rc.setTopLeft(rc.topLeft().toPoint());
    rc.setSize(QSizeF(std::ceil(rc.width()), std::ceil(rc.height())));
    return rc;
  };
  for (const char *corner : {"topleft", "topright", "bottomleft", "bottomright"}) {
    QString id = prefix + "-" + corner;
    if (svg.elementExists(id))
      svgPaint(svg, p, snap(section(corner)).toRect(), id);
  }
  const bool stretch = svg.elementExists("hint-stretch-borders") || svg.elementExists(prefix + "-hint-stretch-borders");
  for (const char *side : {"left", "right", "top", "bottom"}) {
    QString id = prefix + "-" + side;
    QRectF rc = section(side);
    if (!svg.elementExists(id) || rc.isEmpty())
      continue;
    if (stretch) {
      svgPaint(svg, p, rc, id);
    } else {
      QSizeF ns = nat(id) * scale;
      QSize grown(qMax(1, int(std::ceil(ns.width()))), qMax(1, int(std::ceil(ns.height()))));
      QPixmap px(grown);
      px.fill(Qt::transparent);
      QPainter sp(&px);
      sp.setCompositionMode(QPainter::CompositionMode_Source);
      svg.render(&sp, id, QRect(QPoint(0, 0), grown));
      sp.end();
      p.drawTiledPixmap(snap(rc), px);
    }
  }
  p.end();
  return out;
}

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  bool framesMode = false;
  QString dataOverride, colorsOverride;
  QStringList pos;
  for (int i = 1; i < argc; ++i) {
    QString arg = QString::fromLocal8Bit(argv[i]);
    if (arg == "--frames")
      framesMode = true;
    else if (arg == "--data-dir" && i + 1 < argc)
      dataOverride = QString::fromLocal8Bit(argv[++i]);
    else if (arg == "--colors" && i + 1 < argc)
      colorsOverride = QString::fromLocal8Bit(argv[++i]);
    else
      pos << arg;
  }
  int minPos = framesMode ? 4 : 2, maxPos = framesMode ? 5 : 3;
  if (pos.size() < minPos || pos.size() > maxPos) {
    std::cerr << (framesMode ? "usage: tasks-export --frames SVG|THEME OUTPUT HMIN HMAX [COLORS]\n"
                             : "usage: tasks-export SVG|THEME OUTPUT_DIRECTORY [COLORS]\n");
    return 2;
  }
  QString svgPath, colorsPath = !colorsOverride.isEmpty() ? colorsOverride : (pos.size() == maxPos ? pos[maxPos - 1] : QString());
  if (!resolveThemeSvg(pos[0], "widgets/tasks", kdeDataDir(dataOverride), svgPath, colorsPath))
    return 1;
  QSvgRenderer svg(loadRecolouredSvg(svgPath, colorsPath));
  if (!svg.isValid() || svg.elementExists("hint-tile-center"))
    return 1;
  QDir out(pos[1]);
  auto rect = [&](const QString &id) { return svg.transformForElement(id).mapRect(svg.boundsOnElement(id)); };
  auto margin = [&](const QString &pfx, const QString &e, bool vertical) {
    QString hint = pfx + "-hint-" + e + "-margin", id = svg.elementExists(hint) ? hint : pfx + "-" + e;
    auto b = rect(id);
    return vertical ? b.height() : b.width();
  };
  if (framesMode) {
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
        double lw = margin(normal, "left", false), rw = margin(normal, "right", false);
        for (int h = from; h <= to; h++)
          for (int scale : {1, 2}) {
            double w = h + lw + rw;
            if (!frameImage(svg, prefix, w, h, scale).save(out.filePath(QString("frames/%1-%2x%3@%4.png").arg(prefix).arg(w).arg(h).arg(scale))))
              return 1;
            ++count;
          }
      }
    std::cout << "Rendered " << count << " exact KSvg task frames.\n";
    return 0;
  }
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
      if (svg.elementExists(prefix + "-hint-tile-center") || svg.elementExists(prefix + "-hint-compose-over-border"))
        return 1;
      m << "frame\t" << prefix << "\t0\n";
      for (const auto &part : positions) {
        QString id = prefix + "-" + part;
        if (!svg.elementExists(id)) {
          std::cerr << "Missing " << id.toStdString() << "\n";
          return 1;
        }
        auto b = rect(id);
        if (!renderSvgElement(svg, id, qRound(b.width() * 2), qRound(b.height() * 2), out.filePath(id + ".png")))
          return 1;
        m << id << "\t" << b.width() << "\t" << b.height() << "\n";
      }
      m << "margins\t" << prefix << "\t" << margin(prefix, "left", false) << "\t" << margin(prefix, "top", true)
        << "\t" << margin(prefix, "right", false) << "\t" << margin(prefix, "bottom", true) << "\n";
    }
  std::cout << "Exported horizontal task frames and fixed margins.\n";
}
