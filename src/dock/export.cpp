// Extract Oxygen's FrameSvg pieces using the same SVG engine as KDE (QtSvg).
#include <QGuiApplication>
#include <QSvgRenderer>
#include <QPainter>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <iostream>
int main(int argc,char**argv){
 QGuiApplication app(argc,argv);
 if(argc!=3){std::cerr<<"usage: export PANEL.svg OUTPUT_DIR\n";return 2;}
 QSvgRenderer svg(QString::fromLocal8Bit(argv[1]));if(!svg.isValid())return 1;
 QDir out(QString::fromLocal8Bit(argv[2]));QDir().mkpath(out.path());
 QFile manifest(out.filePath("pieces.tsv"));if(!manifest.open(QIODevice::WriteOnly|QIODevice::Text))return 1;QTextStream m(&manifest);
 QStringList sides={"south","west","east","north"},positions={"center","top","bottom","left","right","topleft","topright","bottomleft","bottomright"};
 for(const auto &side:sides){
  bool compose=svg.elementExists(side+"-hint-compose-over-border");
  bool stretch=svg.elementExists("hint-stretch-borders")||svg.elementExists(side+"-hint-stretch-borders");
  if(!stretch||svg.elementExists("hint-tile-center")||svg.elementExists(side+"-hint-tile-center")){std::cerr<<"Unsupported frame hints\n";return 1;}
  m<<"frame\t"<<side<<"\t"<<int(compose)<<"\n";
  for(auto prefix:QStringList{side,"mask-"+side}) for(const auto &pos:positions){
   QString id=prefix+"-"+pos,source=id;
   bool corner=(pos.startsWith("top")||pos.startsWith("bottom"))&&pos!="top"&&pos!="bottom",mirror=false;
   // FrameSvg skips an absent corner. A theme that draws a corner but has no mask for it
   // (Oxygen's mask-north-bottomright) would cut the blur and the composed fill out of a
   // floating panel's corner, so that mask is its opposite corner mirrored left to right;
   // Oxygen's present mask corners are mirror images to within two levels.
   if(!svg.elementExists(id) && corner && prefix.startsWith("mask-") && svg.elementExists(side+"-"+pos)){
    QString opposite=pos.endsWith("left")?QString(pos).replace("left","right"):QString(pos).replace("right","left");
    if(svg.elementExists(prefix+"-"+opposite)){source=prefix+"-"+opposite;mirror=true;}
   }
   if(!svg.elementExists(source)){if(corner)continue;std::cerr<<"Missing "<<id.toStdString()<<"\n";return 1;}
   auto bounds=svg.transformForElement(source).mapRect(svg.boundsOnElement(source));
   int w=qRound(bounds.width()*2),h=qRound(bounds.height()*2);
   if(pos=="center")w=h=1024;
   else if(pos=="top"||pos=="bottom")w=1024;
   else if(pos=="left"||pos=="right")h=1024;
   QImage image(w,h,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
   QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);svg.render(&p,source,QRectF(0,0,w,h));p.end();
   if(mirror)image=image.flipped(Qt::Horizontal);
   if(!image.save(out.filePath(id+".png")))return 1;
   m<<id<<"\t"<<bounds.width()<<"\t"<<bounds.height()<<"\n";
  }
 }
 // KWin panel shadow tiles (PanelShadows: shadow-top ... shadow-topleft), at their natural size;
 // KWin places them around the panel by the enabled borders, it does not stretch a whole frame.
 for(const auto &pos:positions){
  if(pos=="center")continue;
  QString id="shadow-"+pos;
  if(!svg.elementExists(id)){std::cerr<<"Missing "<<id.toStdString()<<"\n";return 1;}
  auto bounds=svg.transformForElement(id).mapRect(svg.boundsOnElement(id));
  QImage image(qRound(bounds.width()*2),qRound(bounds.height()*2),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
  QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);svg.render(&p,id,QRectF(0,0,image.width(),image.height()));p.end();
  if(!image.save(out.filePath(id+".png")))return 1;
  m<<id<<"\t"<<bounds.width()<<"\t"<<bounds.height()<<"\n";
 }
 // KSvg FrameSvg fixed margins (FrameSvgPrivate::updateSizes): a prefix's hint-SIDE-margin
 // element when present, otherwise the size of its SIDE border element. They are independent of
 // the enabled borders; Plasma insets panel contents by them. "thick" is Plasma's thick-panel set.
 for(const auto &prefix:sides+QStringList{"thick","shadow"}){
  auto size=[&](const QString &edge,bool vertical){
   for(auto id:{prefix+"-hint-"+edge+"-margin",prefix+"-"+edge})
    if(svg.elementExists(id)){auto r=svg.transformForElement(id).mapRect(svg.boundsOnElement(id));return vertical?r.height():r.width();}
   return 0.0;
  };
  m<<"margins\t"<<prefix<<"\t"<<size("left",false)<<"\t"<<size("top",true)<<"\t"<<size("right",false)<<"\t"<<size("bottom",true)<<"\n";
 }
 std::cout<<"Exported four directional frames and their masks from Oxygen SVG.\n";
}
