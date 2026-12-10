/* Requires math.h. SkyLight 26B131 FCMP/FCSEL/FRINTA (not fmin). */
static inline double
mak4_reveal_travel(double a, double h, double c, float m, int s)
{
	a = s ? 1 : a;
	return a >= 0 && a <= 1 ?
	               round((1 - a) * (h + (isnan(m)          ? c :
	                                     isnan(c) || c > m ? m :
	                                                         c))) :
	               0;
}
