#include "task-image.hpp"
#include "task-geometry.h"
#include "task-image.h"
#include <memory>

struct mak4_task_art {
 std::shared_ptr<oxygenTask::Theme> theme;
};

extern "C" CGContextRef
mak4_task_art_context(size_t width,size_t height)
{
 return oxygenPanel::context(width,height);
}

extern "C" struct mak4_task_art *
mak4_task_art_open(const char *directory)
{
 static std::map<std::string,std::weak_ptr<oxygenTask::Theme>> themes;
 std::unique_ptr<mak4_task_art> art(new mak4_task_art);
 auto found=themes.find(directory);
 if(found!=themes.end())art->theme=found->second.lock();
 if(!art->theme){
  for(auto entry=themes.begin();entry!=themes.end();)
   if(entry->second.expired())entry=themes.erase(entry);else ++entry;
  art->theme=std::make_shared<oxygenTask::Theme>(directory);
  themes[directory]=art->theme;
 }
 return art.release();
}

extern "C" void
mak4_task_art_close(struct mak4_task_art *art)
{
 delete art;
}

extern "C" struct mak4_task_insets
mak4_task_art_margins(struct mak4_task_art *art,int top)
{
 auto m=art->theme->margins(top);
 return {m.left,m.top,m.right,m.bottom};
}

extern "C" CGImageRef
mak4_task_art_image(struct mak4_task_art *art,int top,unsigned state,
    int hover,double width,double height,double scale)
{
 return art->theme->image(top,oxygenTask::State(state),hover,width,height,scale);
}
