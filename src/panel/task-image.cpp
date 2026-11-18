#include "../dock/frame.hpp"
#include "task-geometry.h"
#include "task-theme.h"
#include "task-image.h"
#include <memory>

struct mak4_task_art {
 oxygenPanel::Assets assets;
 std::string directory;
 mak4_task_theme *cache=nullptr;
 mak4_task_art *next=nullptr;
 unsigned references=1;
 explicit mak4_task_art(const char *path):assets(path),directory(path){}
 ~mak4_task_art(){mak4_task_theme_destroy(cache);}
};
static mak4_task_art *themes;

static int exists(void *context,const char *prefix){
 return static_cast<mak4_task_art *>(context)->assets.find(std::string(prefix)+"-center")!=nullptr;
}
static int margins(void *context,const char *prefix,mak4_task_margins *out){
 auto &assets=static_cast<mak4_task_art *>(context)->assets;
 auto found=assets.margins.find(prefix);if(found==assets.margins.end())return 0;
 auto m=found->second;*out={m.left,m.top,m.right,m.bottom};return 1;
}
static CGImageRef render(void *context,const char *prefix,double w,double h,double scale){
 auto &art=*static_cast<mak4_task_art *>(context);
 // KSvg exports whole frames only for integral task sizes.
 if(w==std::round(w) && h==std::round(h)){
  char path[512];snprintf(path,sizeof(path),"%s/frames/%s-%gx%g@%g.png",art.directory.c_str(),prefix,w,h,scale);
  if(auto image=mak4_image_load(path))return image;
 }
 return oxygenPanel::renderFrame(art.assets,prefix,w,h,scale);
}
extern "C" {
CGContextRef
mak4_task_art_context(size_t w,size_t h){return oxygenPanel::context(w,h);}
struct mak4_task_art *
mak4_task_art_open(const char *directory){
 for(auto art=themes;art;art=art->next)if(art->directory==directory){++art->references;return art;}
 std::unique_ptr<mak4_task_art> art(new mak4_task_art(directory));
 mak4_task_theme_source source{art.get(),exists,margins,render};
 art->cache=mak4_task_theme_create(&source);need(art->cache,"Cannot prepare task theme cache");
 art->next=themes;themes=art.release();return themes;
}
void
mak4_task_art_close(struct mak4_task_art *art){
 if(!art || --art->references)return;
 auto link=&themes;while(*link && *link!=art)link=&(*link)->next;
 *link=art->next;delete art;
}
struct mak4_task_insets
mak4_task_art_margins(struct mak4_task_art *art,int top){
 mak4_task_margins m;need(mak4_task_theme_margins(art->cache,top,&m),"Missing Oxygen task margins");
 return {m.left,m.top,m.right,m.bottom};
}
CGImageRef
mak4_task_art_image(struct mak4_task_art *art,int top,unsigned state,int hover,double w,double h,double scale){
 return mak4_task_theme_image(art->cache,top,state,hover,w,h,scale);
}
const char *
mak4_task_art_prefix(struct mak4_task_art *art,int top,unsigned state,int hover){return mak4_task_theme_prefix(art->cache,top,state,hover);}
void
mak4_task_art_clear(struct mak4_task_art *art){mak4_task_theme_clear(art->cache);}
size_t
mak4_task_art_cached(struct mak4_task_art *art){return mak4_task_theme_cached(art->cache);}
}
