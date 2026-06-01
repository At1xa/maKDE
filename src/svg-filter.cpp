// Preserve upstream SVG bytes except the two substitutions used by our exports.
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
int main(int argc,char **argv){try{
 if(argc==2 && std::string(argv[1])=="qt4"){
  std::string source((std::istreambuf_iterator<char>(std::cin)),{}),output;
  std::regex patterns(R"re(<pattern\b[^>]*?\bid="([^"]+)")re");
  std::set<std::string> ids;
  for(std::sregex_iterator i(source.begin(),source.end(),patterns),end;i!=end;++i)ids.insert((*i)[1].str());
  std::regex elements(R"re(<(?:path|rect|ellipse|circle|polygon)\b[^>]*?/>)re");
  size_t offset=0;
  for(std::sregex_iterator i(source.begin(),source.end(),elements),end;i!=end;++i){
   const auto &match=*i;output.append(source,offset,(size_t)match.position()-offset);
   bool drop=false;for(auto &id:ids)if(match.str().find("url(#"+id+")")!=std::string::npos){drop=true;break;}
   if(!drop)output+=match.str();offset=(size_t)match.position()+match.length();
  }
  output.append(source,offset,std::string::npos);std::cout<<output;
 }else if(argc==4 && std::string(argv[1])=="color"){
  std::string color=argv[2];
  if(!std::regex_match(color,std::regex("#[0-9a-fA-F]{6}")))throw std::runtime_error("invalid SVG text color");
  std::ifstream file(argv[3]);if(!file)throw std::runtime_error("cannot read source SVG");
  std::string source((std::istreambuf_iterator<char>(file)),{});
  std::regex style(R"re(<style\b[^>]*\bid="current-color-scheme"[^>]*>[\s\S]*?</style>)re");
  if(!std::regex_search(source,style))throw std::runtime_error("no current-color-scheme in source SVG");
  std::cout<<std::regex_replace(source,style,"<style id=\"current-color-scheme\" type=\"text/css\">.ColorScheme-Text { color:"+color+"; }</style>");
 }else{std::cerr<<"usage: svg-filter qt4 | color HEX FILE\n";return 2;}
 return std::cout.good()?0:1;
}catch(const std::exception &error){std::cerr<<"svg-filter: "<<error.what()<<"\n";return 1;}}
