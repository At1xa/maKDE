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
	/* SkyLight 995bcbdd56563d16bfa10ab357c2a13e, 0x185cf9564:
	 * FCMP/FCCMP/FCSEL selects these operands on NaN and signed zero;
	 * FRINTA rounds ties away from zero. fmin changes that selection. */
	companion = isnan(maximum) ? companion :
	    isnan(companion) || companion > maximum ? maximum : companion;
	return round((1 - amount) * (height + companion));
}

void
mak4_reveal_seed(struct Mak4RevealState *state, int fullscreen, double value)
{
	state->amount = fullscreen ? 0 : 1;
	if (fullscreen)
		mak4_reveal_update(state, value);
}

int
mak4_reveal_update(struct Mak4RevealState *state, double value)
{
	if (!isfinite(value))
		return 0;
	state->amount = value < 0 ? 0 : value > 1 ? 1 : value;
	return 1;
}

double
mak4_reveal_amount(const struct Mak4RevealState *state, int integrated,
    int fullscreen)
{
	return state->enabled && integrated && fullscreen ? state->amount : 1;
}

int
mak4_reveal_visible(const struct Mak4RevealState *state, int active,
    int integrated, int fullscreen)
{
	return active && mak4_reveal_amount(state, integrated, fullscreen) > 0;
}
