// Optional oracle generated from hash-verified native bytes; no Apple code committed.
#include "../src/menubar/reveal-state.hpp"
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>
extern "C" double originalTravel(double,double,double,float,bool);
int main(){
 unsigned long checked=0;
 auto check=[&](double amount,double height,double companion,float maximum,bool stationary){
  double actual=menuReveal::travel(amount,height,companion,maximum,stationary);
  double expected=originalTravel(amount,height,companion,maximum,stationary);
  ++checked;
  if(!memcmp(&actual,&expected,sizeof actual))return true;
  printf("FAIL amount=%a height=%a companion=%a maximum=%a stationary=%d expected=%a actual=%a\n",amount,height,companion,(double)maximum,stationary,expected,actual);return false;
 };
 double nan=std::numeric_limits<double>::quiet_NaN(),inf=std::numeric_limits<double>::infinity();
 std::vector<double> amounts={-inf,-1.,-0.,0.,.01,.25,.5,.75,.99,1.,2.,inf,nan};
 std::vector<double> heights={0.,24.,32.,48.,49.,64.,100.};
 std::vector<double> companions={-0.,0.,1.,4.5,24.,64.,nan,inf,-inf};
 std::vector<float> maxima={-0.f,0.f,1.f,4.5f,24.f,64.f,(float)nan,(float)inf,(float)-inf};
 for(double a:amounts)for(double h:heights)for(double c:companions)for(float m:maxima)for(bool s:{false,true})if(!check(a,h,c,m,s))return 1;
 std::mt19937_64 random(0x185cf95b0);
 std::uniform_real_distribution<double> amount(-.1,1.1),height(1,200),companion(0,200);
 for(unsigned i=0;i<1000000;++i)if(!check(amount(random),height(random),companion(random),(float)companion(random),i%7==0))return 1;
 for(unsigned i=0;i<1000000;++i){
  uint64_t ab=random(),hb=random(),cb=random();uint32_t mb=(uint32_t)random();
  double a,h,c;float m;
  memcpy(&a,&ab,8);memcpy(&h,&hb,8);memcpy(&c,&cb,8);memcpy(&m,&mb,4);
  if(!check(a,h,c,m,i%7==0))return 1;
 }
 printf("PASS: %lu native-instruction differential cases; all output bits match\n",checked);
}
