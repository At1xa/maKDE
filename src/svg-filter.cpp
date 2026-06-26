// Preserve upstream SVG bytes except the two substitutions used by our exports.
// Sources may be .svg or gzip-compressed .svgz; zlib reads both.
#include <zlib.h>
#include <cstring>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
static std::string slurp(const char *path){
 gzFile file=gzopen(path,"rb");if(!file)throw std::runtime_error(std::string("cannot read ")+path);
 std::string data;char buffer[65536];int n;
 while((n=gzread(file,buffer,sizeof buffer))>0)data.append(buffer,(size_t)n);
 int error;const char *message=n<0?gzerror(file,&error):nullptr;
 std::string reason=message?message:"";gzclose(file);
 if(n<0)throw std::runtime_error(std::string(path)+": "+reason);
 return data;
}
static bool word(char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';}
// True when s at i starts tag name and the name ends there (regex "<name\b").
static bool tag(const std::string &s,size_t i,const char *name){
 size_t n=strlen(name);
 return !s.compare(i,n,name) && (i+n==s.size() || !word(s[i+n]));
}
// Pattern ids: <pattern ... id="ID" with id starting a word, inside the start tag.
static std::vector<std::string> patternIds(const std::string &s){
 std::vector<std::string> ids;
 for(size_t at=s.find("<pattern");at!=std::string::npos;at=s.find("<pattern",at+1)){
  if(!tag(s,at+1,"pattern"))continue;
  size_t end=s.find('>',at);
  for(size_t i=s.find("id=\"",at);i!=std::string::npos && i<end;i=s.find("id=\"",i+1)){
   if(word(s[i-1]))continue;
   size_t close=s.find('"',i+4);
   if(close==std::string::npos || close==i+4)continue;
   ids.push_back(s.substr(i+4,close-i-4));at=close;break;
  }
 }
 return ids;
}
// KDE 4's QtSvg skips pattern fills: drop self-closing shapes that reference one.
static std::string qt4(const std::string &s){
 static const char *shapes[]={"path","rect","ellipse","circle","polygon"};
 auto ids=patternIds(s);std::string_view view(s);std::string out;size_t copied=0;
 for(size_t at=s.find('<');at!=std::string::npos;at=s.find('<',at+1)){
  bool shape=false;for(auto name:shapes)if(tag(s,at+1,name)){shape=true;break;}
  if(!shape)continue;
  size_t end=s.find('>',at);
  if(end==std::string::npos || s[end-1]!='/')continue;
  bool drop=false;
  for(auto &id:ids)if(view.substr(at,end-at).find("url(#"+id+")")!=std::string_view::npos){drop=true;break;}
  if(drop){out.append(s,copied,at-copied);copied=end+1;}
  at=end;
 }
 return out.append(s,copied,std::string::npos);
}
int main(int argc,char **argv){try{
 if(argc==3 && std::string(argv[1])=="qt4"){
  std::cout<<qt4(slurp(argv[2]));
 }else if(argc==4 && std::string(argv[1])=="color"){
  std::string color=argv[2];
  if(!std::regex_match(color,std::regex("#[0-9a-fA-F]{6}")))throw std::runtime_error("invalid SVG text color");
  std::string source=slurp(argv[3]);
  std::regex style(R"re(<style\b[^>]*\bid="current-color-scheme"[^>]*>[\s\S]*?</style>)re");
  if(!std::regex_search(source,style))throw std::runtime_error("no current-color-scheme in source SVG");
  std::cout<<std::regex_replace(source,style,"<style id=\"current-color-scheme\" type=\"text/css\">.ColorScheme-Text { color:"+color+"; }</style>");
 }else{std::cerr<<"usage: svg-filter qt4 FILE | color HEX FILE\n";return 2;}
 return std::cout.good()?0:1;
}catch(const std::exception &error){std::cerr<<"svg-filter: "<<error.what()<<"\n";return 1;}}
