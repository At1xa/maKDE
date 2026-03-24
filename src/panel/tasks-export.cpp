// Oxygen task FrameSvg pieces, rendered by QtSvg. Runtime drawing uses no Qt.
#include <QGuiApplication>
#include <QSvgRenderer>
#include <QPainter>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <iostream>
int main(int argc,char **argv){
 QGuiApplication app(argc,argv);
 if(argc!=3){std::cerr<<"usage: tasks-export tasks.svg OUTPUT_DIRECTORY\n";return 2;}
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
