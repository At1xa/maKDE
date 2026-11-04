#ifndef MAK4_REVEAL_STATE_H
#define MAK4_REVEAL_STATE_H

#ifdef __cplusplus
extern "C" {
#endif

struct Mak4RevealState {
	int enabled;
	double amount;
};

double mak4_reveal_travel(double amount, double height, double companion,
    float maximum, int stationary);
void mak4_reveal_seed(struct Mak4RevealState *state, int fullscreen,
    double value);
int mak4_reveal_update(struct Mak4RevealState *state, double value);
double mak4_reveal_amount(const struct Mak4RevealState *state,
    int integrated, int fullscreen);
int mak4_reveal_visible(const struct Mak4RevealState *state, int active,
    int integrated, int fullscreen);

#ifdef __cplusplus
}
#endif
#endif
