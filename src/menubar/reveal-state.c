#include <math.h>

#include "reveal-state.h"

double
mak4_reveal_travel(double amount, double height, double companion,
    float maximum, int stationary)
{
	if (stationary)
		amount = 1;
	if (!(amount >= 0 && amount <= 1))
		return 0;
	/* SkyLight (26B131, reposition_one_menu_bar reveal arithmetic):
	 * FCMP/FCCMP/FCSEL selects these operands on NaN and signed zero;
	 * FRINTA rounds ties away from zero. fmin changes that selection. */
	companion = isnan(maximum) ? companion :
	    isnan(companion) || companion > maximum ? maximum : companion;
	return round((1 - amount) * (height + companion));
}
