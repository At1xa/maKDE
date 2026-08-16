// Renders each named FrameSvg prefix of an SVG as drawn by its author: the union
// of PREFIX-{topleft..bottomright} element bounds, at 4x, on a transparent canvas.
// Ground truth for comparing our 9-slice composition. Read-only on the SVG.
#include <QGuiApplication>
#include <QSvgRenderer>
#include <QPainter>
#include <QImage>
#include <iostream>
int main(int argc,char **argv){
 QGuiApplication app(argc,argv);
 if(argc<4){std::cerr<<"usage: svg-groups SVG OUTDIR PREFIX...\n";return 2;}
 QSvgRenderer svg(QString::fromLocal8Bit(argv[1]));if(!svg.isValid())return 1;
 for(int i=3;i<argc;i++){
  QString prefix=argv[i];QRectF all;
  for(auto part:{"topleft","top","topright","left","center","right","bottomleft","bottom","bottomright"}){
   QString id=prefix+"-"+part;if(!svg.elementExists(id))continue;
   all|=svg.transformForElement(id).mapRect(svg.boundsOnElement(id));
  }
  if(all.isEmpty()){std::cerr<<"missing "<<argv[i]<<"\n";continue;}
  const double scale=4;QImage image(qCeil(all.width()*scale),qCeil(all.height()*scale),QImage::Format_ARGB32_Premultiplied);image.fill(qEnvironmentVariableIsSet("SVG_BACKGROUND")?QColor(qgetenv("SVG_BACKGROUND").constData()):QColor(Qt::transparent));
  QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
  for(auto part:{"topleft","top","topright","left","center","right","bottomleft","bottom","bottomright"}){
   QString id=prefix+"-"+part;if(!svg.elementExists(id))continue;
   QRectF b=svg.transformForElement(id).mapRect(svg.boundsOnElement(id));
   svg.render(&painter,id,QRectF((b.x()-all.x())*scale,(b.y()-all.y())*scale,b.width()*scale,b.height()*scale));
  }
  painter.end();image.save(QString(argv[2])+"/"+prefix+".png");
  std::cout<<argv[i]<<" "<<all.width()<<"x"<<all.height()<<"\n";
 }
}
