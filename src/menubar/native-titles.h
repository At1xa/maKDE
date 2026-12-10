/* Requires objc/runtime.h. Main thread only. */
struct Mak4NativeTitles {
	int act;
	unsigned long blk, ret, pub;
};
extern struct Mak4NativeTitles mak4_nt;
int mak4_native_titles_admitted(int hok);
int mak4_native_titles_start(void);
void mak4_native_titles_retire(id h);
void mak4_native_titles_restore(void);
int mak4_native_titles_clear(void);
unsigned long mak4_native_titles_windows(void);
#define mak4_native_titles_active() (mak4_nt.act)
#define mak4_native_titles_blocked() (mak4_nt.blk)
#define mak4_native_titles_publications() (mak4_nt.pub)
#define mak4_native_titles_retired() (mak4_nt.ret)
