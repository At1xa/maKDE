#pragma once
#include "../panel/clock-layout.h"
namespace kdeClock {
enum class DateDisplay { Adaptive, BesideTime, BelowTime };
struct Metrics : mak4_clock_metrics {
 Metrics(){static_cast<mak4_clock_metrics&>(*this)=mak4_clock_metrics_default();}
 DateDisplay display=DateDisplay::Adaptive;
};
using Fonts=struct mak4_clock_fonts;
using Widths=mak4_clock_widths;
using Content=struct mak4_clock_content;
inline mak4_clock_metrics inputs(const Metrics &m){auto value=static_cast<const mak4_clock_metrics&>(m);value.display=int(m.display);return value;}
inline bool oneLine(const Metrics &m){auto value=inputs(m);return mak4_clock_one_line(&value);}
inline Fonts fonts(const Metrics &m){auto value=inputs(m);return mak4_clock_fonts(&value);}
inline Content content(const Metrics &m,const Fonts &f,const Widths &w,double space){auto value=inputs(m);return mak4_clock_content(&value,&f,&w,space);}
inline bool showsSeconds(int setting){return mak4_clock_shows_seconds(setting);}
}
