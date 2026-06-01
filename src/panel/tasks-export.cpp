// Oxygen task FrameSvg pieces, rendered by QtSvg. Runtime drawing uses no Qt.
#include <QGuiApplication>
#include <QSvgRenderer>
#include <QPainter>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <iostream>
#include <cmath>
// KSvg 6.32 frame rendering, ported for exact pre-rendered task frames.
// Svg::paint + SvgPrivate::findInCache (svg.cpp:948,563): a FrameSvg contains multiple
// images (framesvg.cpp:69), so each element is rendered as vectors at the target size
// s.toSize()*ratio into makeUniform(boundsOnElement, QRect(0,0,size)), then drawn
// into the (fractional) target rect.
static qreal closestDistance(qreal to,qreal from){ // svg.cpp:802
 qreal a=to-from;
 if(qFuzzyCompare(to,from))return 0;
 else if(to>from){qreal b=to-from-1;return (qAbs(a)>qAbs(b))?b:a;}
 else {qreal b=1+to-from;return (qAbs(a)>qAbs(b))?b:a;}
}
static QRectF makeUniform(const QRectF &orig,const QRectF &dst){ // svg.cpp:816
 if(qFuzzyIsNull(orig.x()) || qFuzzyIsNull(orig.y()))return dst;
 QRectF res(dst);
 qreal div_w=dst.width()/orig.width(),div_h=dst.height()/orig.height();
 qreal div_x=dst.x()/orig.x(),div_y=dst.y()/orig.y();
 if(!qFuzzyIsNull(div_x) && !qFuzzyCompare(div_w,div_x)){
  qreal rem_orig=orig.x()-floor(orig.x()),rem_dst=dst.x()-floor(dst.x());
  qreal offset=closestDistance(rem_dst,rem_orig);res.translate(offset+offset*div_w,0);res.setWidth(res.width()+offset);
 }
 if(!qFuzzyIsNull(div_y) && !qFuzzyCompare(div_h,div_y)){
  qreal rem_orig=orig.y()-floor(orig.y()),rem_dst=dst.y()-floor(dst.y());
  qreal offset=closestDistance(rem_dst,rem_orig);res.translate(0,offset+offset*div_h);res.setHeight(res.height()+offset);
 }
 return res;
}
static void svgPaint(QSvgRenderer &svg,QPainter &p,const QRectF &rect,const QString &id){
 QSize size=rect.size().toSize(); // ratio 1: the frame pixmap is painted in device pixels
 if(size.isEmpty())return;
 QImage image(size,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
 QPainter render(&image);svg.render(&render,id,makeUniform(svg.boundsOnElement(id),QRectF(QPointF(0,0),size)));render.end();
 p.drawImage(rect,image,QRectF(QPointF(0,0),image.size()));
}
// FrameSvgPrivate::generateFrameBackground/contentGeometry/paintCenter/paintCorner/
// paintBorder (framesvg.cpp:643-915) with every border enabled, stretch borders and no
// tiled or composed center (checked below). Device pixel size = logical * scale.
static QImage frameImage(QSvgRenderer &svg,const QString &prefix,double w,double h,double scale){
 auto natural=[&](const QString &id){return svg.elementExists(id)?svg.boundsOnElement(id).size():QSizeF();};
 const double left=natural(prefix+"-left").width(),right=natural(prefix+"-right").width();
 const double top=natural(prefix+"-top").height(),bottom=natural(prefix+"-bottom").height();
 const QSizeF full(w*scale,h*scale);
 QImage out(QSize(std::ceil(full.width()),std::ceil(full.height())),QImage::Format_ARGB32_Premultiplied);out.fill(Qt::transparent);
 QPainter p(&out);p.setCompositionMode(QPainter::CompositionMode_Source);p.setRenderHint(QPainter::SmoothPixmapTransform);
 QRectF content(QPointF(0,0),QSizeF(full.width()-left*scale-right*scale,full.height()-top*scale-bottom*scale));
 if(svg.elementExists(prefix+"-left"))content.translate(left*scale,0);
 if(svg.elementExists(prefix+"-top"))content.translate(0,top*scale);
 if(!content.isEmpty())svgPaint(svg,p,content,prefix+"-center");
 auto section=[&](const QString &part)->QRectF{ // FrameSvgHelpers::sectionRect
  if(part=="top")return QRectF(QPointF(content.left(),0),QSizeF(content.width(),content.top()));
  if(part=="bottom")return QRectF(QPointF(content.left(),content.bottom()),QSizeF(content.width(),full.height()-content.bottom()));
  if(part=="left")return QRectF(QPointF(0,content.top()),QSizeF(content.left(),content.height()));
  if(part=="right")return QRectF(QPointF(content.right(),content.top()),QSizeF(full.width()-content.right(),content.height()));
  if(part=="topleft")return QRectF(QPointF(0,0),QSizeF(content.left(),content.top()));
  if(part=="topright")return QRectF(QPointF(content.right(),0),QSizeF(full.width()-content.right(),content.top()));
  if(part=="bottomleft")return QRectF(QPointF(0,content.bottom()),QSizeF(content.left(),full.height()-content.bottom()));
  return QRectF(QPointF(content.right(),content.bottom()),QSizeF(full.width()-content.right(),full.height()-content.bottom()));
 };
 for(const char *corner:{"topleft","topright","bottomleft","bottomright"}){
  QString id=prefix+"-"+corner;if(!svg.elementExists(id))continue;
  QRectF r=section(corner);r.setTopLeft(r.topLeft().toPoint());r.setSize(QSizeF(std::ceil(r.width()),std::ceil(r.height())));
  svgPaint(svg,p,r.toRect(),id);
 }
 for(const char *side:{"left","right","top","bottom"}){
  QString id=prefix+"-"+side;QRectF r=section(side);
  if(svg.elementExists(id) && !r.isEmpty())svgPaint(svg,p,r,id); // stretchBorders
 }
 p.end();return out;
}
int main(int argc,char **argv){
 QGuiApplication app(argc,argv);
 // --frames SVG OUTPUT HMIN HMAX: whole task frames for icons-only tasks of height H
 // (width H + left + right fixed margins of the normal frame, as the applet lays out).
 if(argc==6 && QString(argv[1])=="--frames"){
  QSvgRenderer svg(QString::fromLocal8Bit(argv[2]));if(!svg.isValid())return 1;
  if(!svg.elementExists("hint-stretch-borders") || svg.elementExists("hint-tile-center"))return 1;
  QDir out(QString::fromLocal8Bit(argv[3]));out.mkpath("frames");
  int from=atoi(argv[4]),to=atoi(argv[5]),count=0;
  for(const auto &edge:QStringList{"","north-","south-"})for(const auto &state:QStringList{"normal","focus","minimized","hover","attention"}){
   QString prefix=edge+state;if(!svg.elementExists(prefix+"-center"))continue;
   if(svg.elementExists(prefix+"-hint-compose-over-border"))return 1;
   QString normal=edge+"normal";
   auto margin=[&](const QString &e){QString hint=normal+"-hint-"+e+"-margin",id=svg.elementExists(hint)?hint:normal+"-"+e;return svg.boundsOnElement(id).width();};
   for(int h=from;h<=to;h++)for(int scale:{1,2}){
    double w=h+margin("left")+margin("right");
    QImage image=frameImage(svg,prefix,w,h,scale);
    if(!image.save(out.filePath(QString("frames/%1-%2x%3@%4.png").arg(prefix).arg(w).arg(h).arg(scale))))return 1;
    ++count;
   }
  }
  std::cout<<"Rendered "<<count<<" exact KSvg task frames.\n";return 0;
 }
 if(argc!=3){std::cerr<<"usage: tasks-export SVG OUTPUT_DIRECTORY\n";return 2;}
 QSvgRenderer svg(QString::fromLocal8Bit(argv[1]));if(!svg.isValid())return 1;
 QDir out(QString::fromLocal8Bit(argv[2]));QDir().mkpath(out.path());
 QFile manifest(out.filePath("pieces.tsv"));if(!manifest.open(QIODevice::WriteOnly|QIODevice::Text))return 1;QTextStream m(&manifest);
 const QStringList positions={"center","top","bottom","left","right","topleft","topright","bottomleft","bottomright"};
 for(const auto &edge:QStringList{"","north-","south-"})for(const auto &state:QStringList{"normal","focus","minimized","hover","attention","launcher-hover","normal-hover","focus-hover","minimized-hover","attention-hover"}){
  QString prefix=edge+state;if(!svg.elementExists(prefix+"-center"))continue;
  // FrameSvgPrivate::paintCenter: tasks has stretch borders and no tiled center
  // or compose-over-border mask. Reject new hints rather than guessing them.
  if(!svg.elementExists("hint-stretch-borders") || svg.elementExists("hint-tile-center") || svg.elementExists(prefix+"-hint-tile-center") || svg.elementExists(prefix+"-hint-compose-over-border"))return 1;
  m<<"frame\t"<<prefix<<"\t0\n";
  for(const auto &part:positions){
   QString id=prefix+"-"+part;
   if(!svg.elementExists(id)){std::cerr<<"Missing "<<id.toStdString()<<"\n";return 1;}
   auto bounds=svg.transformForElement(id).mapRect(svg.boundsOnElement(id));
   QImage image(qMax(1,qRound(bounds.width()*2)),qMax(1,qRound(bounds.height()*2)),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
   QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);svg.render(&painter,id,QRectF(0,0,image.width(),image.height()));painter.end();
   if(!image.save(out.filePath(id+".png")))return 1;
   m<<id<<"\t"<<bounds.width()<<"\t"<<bounds.height()<<"\n";
  }
  auto margin=[&](const QString &edge,bool vertical){
   QString hint=prefix+"-hint-"+edge+"-margin",id=svg.elementExists(hint)?hint:prefix+"-"+edge;
   auto b=svg.transformForElement(id).mapRect(svg.boundsOnElement(id));return vertical?b.height():b.width();
  };
  m<<"margins\t"<<prefix<<"\t"<<margin("left",false)<<"\t"<<margin("top",true)<<"\t"<<margin("right",false)<<"\t"<<margin("bottom",true)<<"\n";
 }
 std::cout<<"Exported Oxygen horizontal task frames and fixed margins.\n";
}
