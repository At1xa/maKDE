#ifndef MAK4_COMPANIONS_H
#define MAK4_COMPANIONS_H

/* Requires CGRect, uint64_t and companion-trace.h. */
struct mak4_companion_literal {
	void *header[4];
	uint64_t mode;
	CGRect bar;
	double travel;
	void *space;
};

struct mak4_companion_native {
	double (*height)(void *);
	CGRect (*bounds)(void *);
	float (*offset)(void *);
	int (*stationary)(void *);
	void (*walk)(void *, void (^)(void *, void *));
	void (*invoke)(struct mak4_companion_literal *, void *, void *);
	CGRect (*windowBounds)(void *);
	void *(*appBarInfo)(unsigned, void *);
	double (*reveal)(void *);
};

struct mak4_companions {
	struct mak4_companion_native native;
	struct mak4_companion_trace trace;
	void **session;
	size_t session_offsets[3];
	double bar_height;
	unsigned placements, moves;
};

#ifdef __cplusplus
extern "C" {
#endif

void mak4_companions_place(struct mak4_companions *state, void *space,
    unsigned connection, double reveal);

#ifdef __cplusplus
}
#endif

#endif
