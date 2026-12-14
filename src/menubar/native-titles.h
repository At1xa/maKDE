/* Requires objc/runtime.h. Main thread only. */
struct MkdNativeTitles {
	int act;
	unsigned long blk, ret, pub;
};
extern struct MkdNativeTitles mkd_nt;
int mkd_native_titles_admitted(int hok);
int mkd_native_titles_start(void);
void mkd_native_titles_retire(id h);
void mkd_native_titles_restore(void);
int mkd_native_titles_clear(void);
unsigned long mkd_native_titles_windows(void);
#define mkd_native_titles_active() (mkd_nt.act)
#define mkd_native_titles_blocked() (mkd_nt.blk)
#define mkd_native_titles_publications() (mkd_nt.pub)
#define mkd_native_titles_retired() (mkd_nt.ret)
