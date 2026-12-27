#if defined(__linux__) || defined(__GLIBC__)
#define _GNU_SOURCE   /* pthread_getattr_np (stack_guard_init); must precede includes */
#endif
#ifdef _WIN32
/* GetCurrentThreadStackLimits (stack_guard_init) needs Windows 8.  MinGW's
 * default _WIN32_WINNT is older, so bump it (only if not already higher) before
 * any header pulls in windows.h. */
# if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0602
#  undef _WIN32_WINNT
#  define _WIN32_WINNT 0x0602
# endif
#endif
#include "k.h"
#include <stdio.h>
#include <limits.h>
#include <string.h>
#include <ctype.h>
#include "scope.h"
#include "fn.h"
#include "ms.h"
#include "watch.h"
#ifndef _WIN32
#include <sys/resource.h>
#include <pthread.h>   /* pthread_getattr_np / pthread_get_stackaddr_np (stack_guard_init) */
#else
#include <windows.h>   /* GetCurrentThreadStackLimits (stack_guard_init) */
#endif
#include "b.h"
#include "fe.h"
#include "io.h"
#include "av.h"

i32 maxr=MAXR;
#ifdef FUZZING
extern long gk_budget;      /* per-eval loop budget (p.c); reset in repl.c */
#endif
char *E[EMAX]={"nyi","rank","length","type","value","range","domain","valence","index","int","parse","stack","reserved","wsfull"};
i32 zeroclamp;
i32 jindent;   /* \j: spaces per level in json text, 0 = compact */

/* RSP stack guard (see k.h).  EVAL margin is generous because stack_low() is
 * probed only every 8th level (perf -- see the guard sites), so up to 8 levels'
 * growth can occur between probes: 1MB/8 = safe to ~128KB/level, far above the
 * ~10KB worst case seen in practice.  It also leaves room for error-reporting/
 * printing after the guard fires.  PRINT margin is small -- kprint_ is probed
 * every call (not the hot path) so it can use the headroom eval left it. */
#define STACK_MARGIN_EVAL  (1024UL*1024)
#define STACK_MARGIN_PRINT (64UL*1024)
/* Error-subconsole eval floor.  A stack error opens a subconsole IN PLACE without
 * unwinding the recursion that tripped the guard (so you can inspect at the error
 * point; only \ unwinds).  That subconsole sits right at stack_floor, so evaluating
 * even `\\` would re-trip stack_low immediately.  Give it a deeper floor: enough
 * headroom below stack_floor to run \\ / simple commands, yet far enough above the
 * true bottom to absorb the every-8th-frame probe gap (~8 * worst ~10KB level). */
#define STACK_MARGIN_SUB   (256UL*1024)
uintptr_t stack_floor, stack_floor_print, stack_floor_sub;

void stack_guard_init(void) {
  /* The danger threshold must be the REAL low end of the stack plus a margin --
   * NOT base-minus-size, because the address of a local here can sit hundreds of
   * KB below the true stack top (initial argv/env/auxv layout, call chain), which
   * would silently eat the margin.  Query the actual bounds from the OS. */
  uintptr_t lo = 0;   /* lowest valid stack address (stack grows down toward it) */
#ifdef _WIN32
  ULONG_PTR wlo, whi;
  GetCurrentThreadStackLimits(&wlo, &whi);
  lo = (uintptr_t)wlo;
#elif defined(__APPLE__)
  uintptr_t top = (uintptr_t)pthread_get_stackaddr_np(pthread_self());
  lo = top - pthread_get_stacksize_np(pthread_self());
#elif defined(__GLIBC__)
  pthread_attr_t a; void *b; size_t sz;
  if(pthread_getattr_np(pthread_self(),&a)==0 && pthread_attr_getstack(&a,&b,&sz)==0) {
    pthread_attr_destroy(&a);
    lo = (uintptr_t)b;
  }
#endif
#ifndef _WIN32
  if(!lo) {
    /* generic fallback (Cygwin, or pthread query failed): rlimit size below a
     * local probe.  Less precise -- err toward firing early. */
    char probe; struct rlimit rl;
    size_t size = (getrlimit(RLIMIT_STACK,&rl)==0 && rl.rlim_cur!=RLIM_INFINITY)
                  ? (size_t)rl.rlim_cur : (8UL<<20);
    if(size < 2*STACK_MARGIN_EVAL) size = 2*STACK_MARGIN_EVAL;
    lo = (uintptr_t)&probe - (size - STACK_MARGIN_EVAL);
  }
#endif
  stack_floor       = lo + STACK_MARGIN_EVAL;
  stack_floor_print = lo + STACK_MARGIN_PRINT;
  stack_floor_sub   = lo + STACK_MARGIN_SUB;
}

static char *P=":+-*%&|<>=~.!@?#_^,$'/\\";

/* reserved symbols */
char *R_NUL,*R_DRAW,*R_DOT,*R_VS,*R_SV,*R_ATAN2,*R_DIV,*R_AND,*R_OR,*R_SHIFT,*R_ROT,*R_XOR,*R_HYPOT,*R_ENCRYPT,*R_DECRYPT,*R_SETENV,*R_RENAME,*R_SQR,*R_ABS,*R_SLEEP,*R_IC,*R_CI,*R_DJ,*R_JD,*R_LT,*R_LOG,*R_EXP,*R_SQRT,*R_FLOOR,*R_CEIL,*R_SIN,*R_COS,*R_TAN,*R_ASIN,*R_ACOS,*R_ATAN,*R_AT,*R_SS,*R_SM,*R_LSQ,*R_SINH,*R_COSH,*R_TANH,*R_ERF,*R_ERFC,*R_GAMMA,*R_LGAMMA,*R_RINT,*R_TRUNC,*R_NOT,*R_KV,*R_VK,*R_VAL,*R_BD,*R_DB,*R_HB,*R_BH,*R_ZB,*R_BZ,*R_MD5,*R_SHA1,*R_SHA2,*R_GETENV,*R_SVD,*R_LU,*R_QR,*R_LDU,*R_RREF,*R_DET,*R_MAG,*R_PRIME,*R_FACTOR,*R_GCD,*R_LCM,*R_MODINV,*R_EXIT,*R_DEL,*R_DO,*R_WHILE,*R_IF,*R_IN,*R_DVL,*R_BIN,*R_BINL,*R_LIN,*R_DV,*R_DI,*R_GTIME,*R_LTIME,*R_TL,*R_MUL,*R_INV,*R_CHOOSE,*R_ROUND,*R_SSR,*R_EP,*R_TIMER,*R_WATCH,*R_JK,*R_KJ;

/* reserved names -- single source of truth.  kinit() interns each name into
   its R_* global, kreserved() scans it, and scope_init() builds the .r
   namespace from it, so a name added here is automatically reserved and
   listed by !.r */
static const struct { char **p; const char *nm; } RTAB[] = {
  {&R_NUL,"nul"},{&R_DRAW,"draw"},{&R_DOT,"dot"},{&R_VS,"vs"},{&R_SV,"sv"},
  {&R_ATAN2,"atan2"},{&R_DIV,"div"},{&R_AND,"and"},{&R_OR,"or"},
  {&R_SHIFT,"shift"},{&R_ROT,"rot"},{&R_XOR,"xor"},{&R_HYPOT,"hypot"},
  {&R_ENCRYPT,"encrypt"},{&R_DECRYPT,"decrypt"},{&R_SETENV,"setenv"},
  {&R_RENAME,"rename"},{&R_SQR,"sqr"},{&R_ABS,"abs"},{&R_SLEEP,"sleep"},
  {&R_IC,"ic"},{&R_CI,"ci"},{&R_DJ,"dj"},{&R_JD,"jd"},{&R_LT,"lt"},
  {&R_LOG,"log"},{&R_EXP,"exp"},{&R_SQRT,"sqrt"},{&R_FLOOR,"floor"},
  {&R_CEIL,"ceil"},{&R_SIN,"sin"},{&R_COS,"cos"},{&R_TAN,"tan"},
  {&R_ASIN,"asin"},{&R_ACOS,"acos"},{&R_ATAN,"atan"},{&R_AT,"at"},
  {&R_SS,"ss"},{&R_SM,"sm"},{&R_LSQ,"lsq"},{&R_SINH,"sinh"},
  {&R_COSH,"cosh"},{&R_TANH,"tanh"},{&R_ERF,"erf"},{&R_ERFC,"erfc"},
  {&R_GAMMA,"gamma"},{&R_LGAMMA,"lgamma"},{&R_RINT,"rint"},
  {&R_TRUNC,"trunc"},{&R_NOT,"not"},{&R_KV,"kv"},{&R_VK,"vk"},
  {&R_VAL,"val"},{&R_BD,"bd"},{&R_DB,"db"},{&R_HB,"hb"},{&R_BH,"bh"},
  {&R_ZB,"zb"},{&R_BZ,"bz"},{&R_MD5,"md5"},{&R_SHA1,"sha1"},
  {&R_SHA2,"sha2"},{&R_GETENV,"getenv"},{&R_SVD,"svd"},{&R_LU,"lu"},
  {&R_QR,"qr"},{&R_LDU,"ldu"},{&R_RREF,"rref"},{&R_DET,"det"},
  {&R_MAG,"mag"},{&R_PRIME,"prime"},{&R_FACTOR,"factor"},{&R_GCD,"gcd"},
  {&R_LCM,"lcm"},{&R_MODINV,"modinv"},{&R_EXIT,"exit"},{&R_DEL,"del"},
  {&R_DO,"do"},{&R_WHILE,"while"},{&R_IF,"if"},{&R_IN,"in"},
  {&R_BIN,"bin"},{&R_BINL,"binl"},{&R_LIN,"lin"},{&R_DVL,"dvl"},
  {&R_DV,"dv"},{&R_DI,"di"},{&R_GTIME,"gtime"},{&R_LTIME,"ltime"},
  {&R_TL,"tl"},{&R_MUL,"mul"},{&R_INV,"inv"},{&R_CHOOSE,"choose"},
  {&R_ROUND,"round"},{&R_SSR,"ssr"},{&R_EP,"ep"},{&R_TIMER,"timer"},
  {&R_WATCH,"watch"},{&R_JK,"jk"},{&R_KJ,"kj"},
};
static const i32 NRTAB=sizeof(RTAB)/sizeof(*RTAB);
i32 kreserved_n(void) { return NRTAB; }
char *kreserved_i(i32 j) { return *RTAB[j].p; }

/* reserved-name membership is checked on EVERY assignment (scope_set_), so
   the test must be cheap: a small open-addressing set over the interned
   pointers, filled by kinit right after it interns the R_* globals.  ~40%
   load, so a lookup is 1-2 probes instead of a walk of the whole table
   (which showed up at ~16% of a global-assign-heavy workload). */
#define RHN 256
static char *RHASH[RHN];
static inline u32 rslot(char *p) {
  u64 h=(u64)p; h^=h>>33; h*=0xff51afd7ed558ccd; h^=h>>29;
  return (u32)h&(RHN-1);
}

void kinit(void) {
  /* Recursion is bounded by TWO independent caps (see k.h): stack_low() guards
   * the real C stack (handles the variable per-level cost -- ~1.2KB trivial to
   * ~10KB adverb-nested), and maxr caps the depth COUNTER so it can't overrun
   * the EVALDEPTH-row A0/params arrays.  So maxr is just the array bound now, not
   * a stack-size estimate. */
  stack_guard_init();
  maxr=EVALDEPTH-16;
#ifdef ASAN_ENABLED
  /* &local is unreliable under ASAN (shadow stack) so stack_low() is a no-op;
   * fall back to a small count cap to keep deep recursion off the real stack. */
  maxr=100;
#endif
#ifdef __EMSCRIPTEN__
  maxr=1000;
#endif
  /* reserved */
  { i32 j;
    for(j=0;j<NRTAB;j++) *RTAB[j].p=sp((char*)RTAB[j].nm);
    for(j=0;j<NRTAB;j++) {
      u32 s=rslot(*RTAB[j].p);
      while(RHASH[s]&&RHASH[s]!=*RTAB[j].p) s=(s+1)&(RHN-1);
      RHASH[s]=*RTAB[j].p;
    }
  }
}

/* prints bare?  Exactly when the lexer (lex.c gsym_) reads the bare spelling
   `s back as this one symbol, so print and read round-trip spelling for
   spelling: the spelling of a name -- segments (a letter, then letters or
   digits) joined by single dots, with an optional leading dot -- and the
   empty symbol, which prints as a bare backtick.  A dot that no letter
   follows is the verb, not part of a symbol, so anything else is quoted:
   `"a b", `"1a", `"a.", `"a.1", `".".  A dict key (dict.c nameseg) is one
   segment of this: `a.b prints bare but is a path, not a key. */
static i32 vname(char *s, i32 n) {
  i32 i;
  if(!n) return 1;
  if(s[0]!='.'&&!isalpha((unsigned char)s[0])) return 0;
  for(i=0;i<n;i++) {
    if(s[i]=='.') { if(i+1>=n||!isalpha((unsigned char)s[i+1])) return 0; }
    else if(!isalnum((unsigned char)s[i])) return 0;
  }
  return 1;
}

static i32 ffix(char *ds, i32 a0) {
  if(strchr(ds,'.')||strchr(ds,'e')) return 0;
  if(!strcmp(ds,"inf")) { sprintf(ds,"0i"); return 0; }
  if(!strcmp(ds,"nan")) { sprintf(ds,"0n"); return 0; }
  if(!strcmp(ds,"-inf")) { sprintf(ds,"-0i"); return 0; }
  return a0;
}

static void pc_(u8 c) {
  if((c<32||c>126)) {
    if(c==8) mprintf("\\b");
    else if(c==9) mprintf("\\t");
    else if(c==10) mprintf("\\n");
    else if(c==13) mprintf("\\r");
    else mprintf("\\%03o",c);
  }
  else {
    if(c==34) mprintf("\\\"");
    else if(c==92) mprintf("\\\\");
    else mprintf("%c",c);
  }
}
static void pc(K x, char *s, char *e) {
  mprintf("%s\"",s); pc_(ck(x)); mprintf("\"%s",e);
}
static void pca(K x, char *s, char *e) {
  char *pxc=px(x);
  if(nx==1) mprintf("%s,\"",s);
  else mprintf("%s\"",s);
  i(nx,pc_(pxc[i]))
  mprintf("\"%s",e);
}
static void pi_(i32 i) {
  if(i==INT32_MAX) mprintf("0I");
  else if(i==INT32_MIN) mprintf("0N");
  else if(i==INT32_MIN+1) mprintf("-0I");
  else mprintf("%d",i);
}
static void pi(K x, char *s, char *e) {
  mprintf("%s",s); pi_(ik(x)); mprintf("%s",e);
}
static void pia(K x, char *s, char *e) {
  i32 *pxi=px(x);
  if(!nx) mprintf("%s!0%s",s,e);
  else if(1==nx) { mprintf("%s,",s); pi_(pxi[0]); mprintf("%s",e); }
  else i(nx,pi(pxi[i],i?"":s,i<nx-1?" ":e))
}
/* long (type 8): the `j` suffix marks the value/vector as 64-bit.  Sentinels
   always carry `j`; ordinary elements print bare except the last, which gets
   `j` to flag the whole vector (mirrors float's trailing `.0` in pfa). */
static void pj_(i64 j) {
  if(j==J_INF) mprintf("0Ij");
  else if(j==J_NULL) mprintf("0Nj");
  else if(j==J_NINF) mprintf("-0Ij");
  else mprintf("%lldj",(long long)j);
}
static void pj(K x, char *s, char *e) {
  mprintf("%s",s); pj_(jk(x)); mprintf("%s",e);
}
static void pja(K x, char *s, char *e) {
  i64 j,*pxj=px(x);
  if(!nx) { mprintf("%s!0j%s",s,e); return; }
  if(1==nx) { mprintf("%s,",s); pj_(pxj[0]); mprintf("%s",e); return; }
  for(u64 i=0;i<nx;i++) {
    j=pxj[i];
    mprintf("%s",i?"":s);
    if(i==nx-1) { pj_(j); mprintf("%s",e); }
    else if(j==J_INF)  mprintf("0Ij ");
    else if(j==J_NULL) mprintf("0Nj ");
    else if(j==J_NINF) mprintf("-0Ij ");
    else mprintf("%lld ",(long long)j);
  }
}

/* Finite-float text for the interchange writers (csv in io.c, json.c): the
   display rule of 5: -- \p precision, \z zeroclamp, and a trailing .0 so the
   text re-reads as a float.  Callers spell NaN/inf themselves (the spellings
   differ per format).  ds is a 256-byte scratch. */
void kfmtf(char *ds, double f) {
  if(zeroclamp && f!=0.0 && fabs(f)<1e-12) f=0.0;
  snprintf(ds,256,"%0.*g",precision,f);
  if(!strchr(ds,'.')&&!strchr(ds,'e')) snprintf(ds+strlen(ds),256-strlen(ds),".0");
}
/* f32: at most 9 significant digits (FLT_DECIMAL_DIG); no `e` suffix */
void kfmte(char *ds, float f) {
  int p32 = precision<9?precision:9;
  double d=(double)f;
  if(zeroclamp && d!=0.0 && fabs(d)<1e-12) d=0.0;
  snprintf(ds,256,"%0.*g",p32,d);
  if(!strchr(ds,'.')&&!strchr(ds,'e')) snprintf(ds+strlen(ds),256-strlen(ds),".0");
}
static void pf_(double f) {
  char ds[256];
  if(isinf(f)&&f>0.0) mprintf("0i");
  else if(isnan(f)) mprintf("0n");
  else if(isinf(f)&&f<0.0) mprintf("-0i");
  else { kfmtf(ds,f); mprintf("%s",ds); }
}
static void pf(K x, char *s, char *e) {
  mprintf("%s",s); pf_(fk(x)); mprintf("%s",e);
}
static void pfa(K x, char *s, char *e) {
  i32 a0=1;
  u64 i;
  char ds[256];
  double f,*pxf=px(x);
  if(!nx) mprintf("%s0#0.0%s",s,e);
  else if(1==nx) { mprintf("%s,",s); pf_(pxf[0]); mprintf("%s",e); }
  else {
    for(i=0;i<nx;i++) {
      f=pxf[i];
      if(isinf(f)&&f>0.0) { sprintf(ds,"0i"); a0=0; }
      else if(isnan(f)) { sprintf(ds,"0n"); a0=0; }
      else if(isinf(f)&&f<0.0) { sprintf(ds,"-0i"); a0=0; }
      else {
        if(zeroclamp && f!=0.0 && fabs(f)<1e-12) f=0.0;
        /* a bare "-0" lexes back as the int 0, so -0.0 carries its own `.0` */
        if(f==0.0&&signbit(f)) { memcpy(ds,"-0.0",5); a0=0; }
        else { sprintf(ds,"%0.*g",precision,f); a0=ffix(ds,a0); }
      }
      if(i==nx-1) {
        if(a0) snprintf(ds+strlen(ds),sizeof(ds)-strlen(ds),".0");
        mprintf("%s%s%s",ds,i?"":s,e);
      }
      else mprintf("%s%s ",i?"":s,ds);
    }
  }
}

/* float32 (type 9): print with a trailing `e` flagging the type, sentinels
   0ne/0ie/-0ie.  Every vector element carries `e` (a bare decimal would lex
   back as f64 and force the vector to f64, unlike the neutral ints in pja). */
/* format a float32 into ds as a self-contained f32 literal (with `.`/exp +
   trailing `e`); whole numbers get `.0` so 1.0e prints, not 1e. */
static void efmt(char *ds, float f) {
  kfmte(ds,f);
  memcpy(ds+strlen(ds),"e",2);  /* "e" + nul */
}
static void pe_(float f) {
  char ds[256];
  if(isinf(f)&&f>0.0f) mprintf("0ie");
  else if(isnan(f)) mprintf("0ne");
  else if(isinf(f)&&f<0.0f) mprintf("-0ie");
  else { efmt(ds,f); mprintf("%s",ds); }
}
static void pe(K x, char *s, char *e) {
  mprintf("%s",s); pe_(ek(x)); mprintf("%s",e);
}
/* vector: f64-style.  Only the LAST element carries the `e` type flag; every
   non-last finite value prints bare (plain int or decimal, like an f64) and
   still round-trips to -9 because the trailing `e` makes the whole literal
   real (mirrors the `j` on a long vector's last element).  Sentinels keep
   their `e` form (0ne/0ie/-0ie) since the bare 0n/0i would be f64. */
static void pea(K x, char *s, char *e) {
  char ds[256];
  int p32 = precision<9?precision:9;
  float f,*pxe=px(x);
  if(!nx) { mprintf("%s0#0.0e%s",s,e); return; }
  if(1==nx) { mprintf("%s,",s); pe_(pxe[0]); mprintf("%s",e); return; }
  for(u64 i=0;i<nx;i++) {
    int last=(i==nx-1);
    f=pxe[i];
    if(isinf(f)&&f>0.0f) memcpy(ds,"0ie",4);
    else if(isnan(f)) memcpy(ds,"0ne",4);
    else if(isinf(f)&&f<0.0f) memcpy(ds,"-0ie",5);
    else {
      double d=(double)f;
      if(zeroclamp && d!=0.0 && fabs(d)<1e-12) d=0.0;
      if(d==0.0&&signbit(d)) memcpy(ds,"-0.0",5);   /* bare "-0" would lex as int 0 */
      else sprintf(ds,"%0.*g",p32,d);
      if(last) {  /* last element flags the vector's real type */
        { size_t L=strlen(ds);
          if(!strchr(ds,'.')&&!strchr(ds,'e')&&!strchr(ds,'E')) memcpy(ds+L,".0e",4);
          else memcpy(ds+L,"e",2); }  /* + nul */
      }
      /* else: non-last value prints f64-style (bare) */
    }
    mprintf("%s%s%s", i?"":s, ds, last?e:" ");
  }
}

static void ps_(char *s) {
  char *e;
  i32 v;
  if(!s) { mprintf("`"); return; }
  v=vname(s,strlen(s));
  e=xesc(s);
  if(!v) mprintf("`\"%s\"",e);
  else mprintf("`%s",e);
  xfree(e);
}
static void ps(K x, char *s, char *e) {
  mprintf("%s",s); ps_(sk(x)); mprintf("%s",e);
}
static void psa(K x, char *s, char *e) {
  char **pxs=px(x);
  if(!nx) mprintf("%s0#`%s",s,e);
  else if(nx==1) { mprintf("%s,",s); ps_(pxs[0]); mprintf("%s",e); }
  else { mprintf("%s",s); i(nx,ps_(pxs[i]); if(i<nx-1)mprintf(" ")) mprintf("%s",e); }
}

/* Two pieces of a function's display meet at offset at of the print buffer: the
   left operand and the verb of a fixed dyad, the seed and the verb of a seeded
   fold, two members of a composition.  They are printed side by side, k style
   (1+, {x}-, "abc"in), except where the two would then read as one token: a
   number or a symbol running into a named verb or a file verb (`a in printed
   `ain, 1 jd printed 1jd, `f 0: printed `f0:), two names (abs floor printed
   absfloor), and a dot after a number or a name or before either (1 2 3 . printed
   1 2 3., a float vector), and the empty symbol before a string (` "a" printed
   `"a", the symbol a).  A space goes there, so the display reads back as
   the function it shows (t837). */
static int pjw(int c) { return isalnum((unsigned char)c)||c=='.'; }
static void pjoin(size_t at) {
  const char *m=mbuffer();
  if(at && at<mlen() && (((pjw(m[at-1])||m[at-1]=='`') && pjw(m[at])) || (m[at-1]=='`' && m[at]=='"'))) mgap(at);
}

/* A plain value shown inside a function's display -- the left operand of a
   fixed dyad, a seed, a value member of a train -- has to read back as that
   value (t849):

   - a spelling that opens with a verb is closed in parentheses: a list of
     one or no items (,1  !0  0#0.0  ,"a") and a dictionary.  (,1)+ was
     printed ,1+ , the train of , and 1+ .
   - nul is spelled out; it prints as nothing, so nul, was printed , .
   - a member that would run into the literal after it is closed in
     parentheses: two numbers or two symbols side by side are one vector.
     w 1 - abs is (10 20 30)1-abs, not 10 20 30 1-abs.
   - a negative literal right after a noun, ) or ] gets a space in front;
     without it the minus is the dyad: (10 20 30) -1 abs .  After a verb, a
     verb's name or a lambda the lexer reads the literal as it stands, and no
     space is added: 2+-3 abs, abs-1+, {x*2}-1+ .
   - a number after a minus that would take it for its sign gets a space in
     front: the lexer reads -1 as a literal unless a noun stands directly
     before the minus, and a lambda or a verb's name does not count.
     {x*2}- 1+ was printed {x*2}-1+ , the lambda and the fixed dyad -1+ . */
static int pvplain(K v) { return v && !E(v) && (!s(v) || 0x80==s(v)); }
static int pvopen(K v) {  /* spelling opens with a verb */
  if(0x80==s(v)) return 1;
  if(T(v)<0) return n(v)<2 && !(-3==T(v) && !n(v));
  return !T(v) && 1==n(v);
}
static int pvclass(K v) {  /* 1 number, 2 symbol: two of a class side by side lex as one vector */
  i8 t=T(v)<0?-T(v):T(v);
  if(s(v) || pvopen(v)) return 0;
  return (1==t||2==t||8==t||9==t) ? 1 : 4==t ? 2 : 0;
}
/* the plain value a member's spelling opens with: the member, or the left
   operand of a fixed dyad */
static K pvlead(K m) {
  if(pvplain(m)) return m;
  if(0xd0==s(m)) { K a=((K*)px(m))[0]; if(pvplain(a)) return a; }
  return 0;
}
/* the value member m needs parentheses in front of the member after it */
static int pvparen(K m, K after) {
  K l;
  if(!pvplain(m)) return 0;
  if(pvopen(m)) return 1;
  l=pvlead(after);
  return l && pvclass(m) && pvclass(m)==pvclass(l);
}
static void pv(K v, char *s, char *e, char *s0) {
  if(v==null) mprintf("%snul%s",s,e);
  else if(pvplain(v) && pvopen(v)) { mprintf("%s(",s); kprint_(v,"","",s0); mprintf(")%s",e); }
  else kprint_(v,s,e,s0);
}
/* a verb held as a value: a primitive, a named dyad, either with an adverb */
static int pvbare(K m) {
  if(0xda==s(m)) { K f=((K*)px(m))[0]; return 0xc0==s(f)||0xc7==s(f); }
  return 0xc0==s(m)||0xc7==s(m)||0xce==s(m);
}
/* a fixed dyad whose left operand is a verb, printed (abs)+ , (+/)- : in
   front of another member those parentheses would read as a member of their
   own, (abs)+floor as the train of abs, + and floor, so the fixed dyad is
   closed in parentheses of its own: ((abs)+)floor.  A left operand that is a
   noun to the parser -- a lambda with an adverb, a fixed dyad, a train --
   reads back as it stands: ({x}')+- , (1+),abs . */
static int pvfnseed(K m) {
  K a;
  if(0xd0!=s(m)) return 0;
  a=((K*)px(m))[0];
  return a && !E(a) && (0xc6==s(a)||0xc9==s(a)||pvbare(a));
}
/* A bare verb written after a noun or a closing parenthesis takes what
   stands there as its left operand: 10 20 30+abs is 10 20 30+ then abs.  A
   noun standing in a train before a verb member (w b abs with b:+) is not
   that: it is applied to what the verb returns.  Juxtaposition is @ left
   unwritten, so here the display writes it: 10 20 30@+abs.  The same after a
   function closed in parentheses when a value comes next, which it would be
   applied to on the spot: ((abs)+)@2+ (t849).
   closed: 0 the member stands as it is, 1 a value in parentheses, 2 a
   function in parentheses. */
static int pvnoun(K m) {
  if(m==null||pvplain(m)||0xc3==s(m)) return 1;
  return 0xd9==s(m) && 0xc3==s(((K*)px(m))[0]);
}
static void pvapply(K *pff, u64 nf, u64 i, int closed) {
  K nxt;
  if(i+1>=nf) return;
  nxt=pff[i+1];
  if(pvbare(nxt) ? (closed||pvnoun(pff[i])) : (2==closed && nxt!=null && pvlead(nxt))) mprintf("@");
}
/* Does the text of length e end a noun, as the lexer sees it when a minus
   comes next: a number, a symbol, a string, nul, a closing ) or ].  There the
   minus is the dyad.  After anything else -- a verb, an adverb, a verb's name
   (abs-1 is abs and -1), a lambda's brace -- it is the sign of a number that
   follows it. */
static int pvnounend(const char *b, size_t e) {
  size_t i=e;
  int c;
  if(!e) return 0;
  c=(unsigned char)b[e-1];
  if(')'==c||']'==c||'"'==c||'`'==c) return 1;
  if(!isalnum(c)) return 0;
  while(i && (isalnum((unsigned char)b[i-1])||'.'==b[i-1]||'_'==b[i-1])) --i;
  if(i && '`'==b[i-1]) return 1;                /* symbol */
  if(!isalpha((unsigned char)b[i])) return 1;   /* number */
  return 3==e-i && !strncmp(b+i,"nul",3);
}
/* a bracket projection of a verb, -[1;] mul[2;]: a verb to the parser, but
   the left operand of a , @ or . that comes after it.  In front of one of
   those held as a member it is closed in parentheses and applied: (-[1;])@,abs */
static int pvverbproj(K m) { return 0xd9==s(m) && 0xc3!=s(((K*)px(m))[0]); }
static int pvopverb(K m) { u32 c; if(0xc0!=s(m)) return 0; c=ck(m)%32; return c<strlen(P) && strchr(",@.",P[c]); }
/* a lambda with an adverb, ({x+y}/): in front of another member it keeps its
   parentheses, {x+y}/abs is the fold applied to abs */
static int pvavlam(K m) { return 0xda==s(m) && 0xc3==s(((K*)px(m))[0]); }
/* a fixed dyad whose left operand is a bracket projection of a verb,
   (-[1;])+ : alone it is printed -[1;]+ , but in front of another member the
   projection would join the train as a verb of its own, so it keeps its
   parentheses there: (-[1;])+abs */
static int pvprojseed(K m) {
  K a;
  if(0xd0!=s(m)) return 0;
  a=((K*)px(m))[0];
  return a && !E(a) && 0xd9==s(a) && 0xc3!=s(((K*)px(a))[0]);
}
/* the verb of a fixed dyad */
static void pd0verb(K v, char *e, char *s0) {
  if(s(v)) kprint_(v,"",e,s0);
  else { u32 c=ck(v)%32; if(c<strlen(P)) mprintf("%c%s",P[c],e); else mprintf("%s",e); }
}
/* member i of a composition, after the members before it */
static void pvmember(K *pff, u64 nf, u64 i) {
  K m=pff[i];
  int closed=0;
  if(i+1<nf && (pvparen(m,pff[i+1]) || pvfnseed(m) || pvavlam(m) || (pvverbproj(m) && pvopverb(pff[i+1])))) {
    mprintf("("); kprint_(m,"","",""); mprintf(")");
    closed=pvavlam(m)?0:pvplain(m)?1:2;
  }
  else {
    size_t at=mlen();
    if(m==null) mprintf("nul");
    else if(i+1<nf && pvprojseed(m)) { K *pm=px(m); mprintf("("); kprint_(pm[0],"","",""); mprintf(")"); pd0verb(pm[1],"",""); }
    else kprint_(m,"","","");
    if(i && at && at<mlen()) {
      const char *b=mbuffer();
      int sp=0;
      if(pvlead(m)) {
        /* a negative literal where the minus would be the dyad; a number
           after a minus that would take it for its sign */
        if('-'==b[at]) { if(pvnounend(b,at)) mgap(at); sp=1; }
        else if('-'==b[at-1] && (isdigit((unsigned char)b[at])||'.'==b[at]) && !pvnounend(b,at-1)) { mgap(at); sp=1; }
      }
      if(!sp) pjoin(at);
    }
  }
  pvapply(pff,nf,i,closed);
}

const char* kprint_(K x, char *s, char *e, char *s0) {
  K *px;
  i32 sm=32,sp=0;
  char *s2;
  typedef struct { K x; char *s,*e,*s0; } SF;

  /* Guard against unbounded C recursion: the list path below is iterative,
     but verb/projection/composition subtypes (0xd9/0xda/0xc5/0xc6 ...) still
     recurse via kprint_.  A pathological projection/adverb chain can nest
     deeply enough to overflow the C stack, so cap the depth at maxr (the same
     recursion bound used elsewhere) and elide deeper structure with "..."
     (suppressed when the buffer already ends in one, so adjacent elided
     members fuse into a single ellipsis).  The display channel is lossy by
     design (\p precision, \v column truncation) -- but 5: is a PROGRAM's
     string, so it must never yield a non-round-tripping display: kprint_
     can't return KERR_STACK itself (char*), so set kprint_deep and let
     fivecolon1 surface the stack error.  Single-threaded, so the static
     depth counter and flag are safe. */
  static i32 d=0;
  if(++d>maxr || stack_print_low()) {
    --d; kprint_deep=1;
    /* fuse only truly adjacent ellipses: with a nonempty prefix/suffix the
       structural characters must still be emitted */
    const char *mb=mbuffer(); size_t ml=strlen(mb);
    if((s&&*s)||(e&&*e)||!(ml>=3 && !strcmp(mb+ml-3,"...")))
      mprintf("%s...%s",s?s:"",e?e:"");
    return mbuffer();
  }

  SF *stack=xmalloc(sizeof(SF)*sm);
  if(!stack) abort();
  stack[sp++] = (SF){ x, xstrdup(s), xstrdup(e), xstrdup(s0) };

  while(sp>0) {
    SF *f=&stack[--sp];
    K x=f->x;
    char *s=f->s;
    char *e=f->e;
    char *s0=f->s0;

    if(!x) { mprintf("%s%s",s,e); if(s) xfree(s); if(e) xfree(e); if(s0) xfree(s0); continue; }

    switch(s(x)) {
    case 0xc0:;
      u32 c=ck(x)%32;
      if(c<strlen(P)) mprintf("%s%c%s",s,P[ck(x)%32],e);
      else mprintf("%s%s",s,e);
      break;
    case 0xda: { /* (f;av) modified-verb wrapper, replaces 0xc1/0xc2 */
      K *pw=px(x); K wf=pw[0]; K wav=pw[1];
      char *avp=(T(wav)==-3 && n(wav)>0) ? (char*)px(wav) : "";
      if(0xc3==s(wf)) {
        /* Pass 2b-step-4: print inner lambda then suffix the av.
           0xc4 retired in Pass 4 -- the inner of a 0xda is now
           always 0xc3. */
        kprint_(wf,s,"",s0);
        mprintf("%s%s",avp,e);
        break;
      }
      if(0xd9==s(wf)) {
        /* Issue #2 Pass 9: option-B display for adverbed projection.
           The structure 0xda(0xd9(0xd9(... f ...), args_outer), av)
           encodes args bound from inner to outer with the av string
           lumped on top.  Display as `f[args0]<av0>[args1]<av1>...`
           by walking the d9 chain and interleaving one av char per
           bracket boundary so `f[1]'[2]` prints as `f[1]'[2]`
           (preserving the input shape) rather than the canonical
           `f[1][2]'`.  Leftover av characters trail the outermost
           bracket. */
        K stack9[64]; int nstack=0;
        K base=wf;
        while(0xd9==s(base) && nstack<64) {
          K *pd=px(base);
          stack9[nstack++]=pd[1];
          base=pd[0];
        }
        kprint_(base,s,"",s0);
        u64 navp_n=strlen(avp);
        for(int li=nstack-1; li>=0; --li) {
          mprintf("[");
          {
            K g2=stack9[li]; K *pg2=px(g2);
            i(n(g2),kprint_(pg2[i],"","",s0);if(i<n(g2)-1) mprintf(";"))
          }
          mprintf("]");
          int slot=(nstack-1)-li; /* 0 = innermost args boundary */
          if((u64)slot<navp_n) {
            char ac=avp[slot];
            mprintf("%c",ac);
          }
        }
        if(navp_n>(u64)nstack) mprintf("%s",avp+nstack);
        mprintf("%s",e);
        break;
      }
      if(0xda==s(wf) || 0xc5==s(wf)) {
        /* Issue #2 Pass 5 step 3: 0xda(0xd9, av) projection-
           with-each form generated by fapply NEST+av-lift.
           Print inner shape then suffix av.  (Pass 9: the d9
           case above peels its own chain; this branch still
           covers nested 0xda/0xc5 inner. */
        /* An adverb on a composition applies to the whole of it, so the
           composition is delimited: (floor sqrt)/.  Bare, floor sqrt/ reads
           back as floor composed with sqrt/.  (One that carries an adverb of
           its own, from an older serialized value, prints its own parens.) */
        if(0xc5==s(wf) && !n(((K*)px(wf))[1])) {
          mprintf("%s(",s); kprint_(wf,"","",s0); mprintf(")%s%s",avp,e);
          break;
        }
        kprint_(wf,s,"",s0);
        mprintf("%s%s",avp,e);
        break;
      }
      if(0xd0==s(wf)||0xd7==s(wf)) {
        /* likewise a fixed dyad: (10-)/ is the projection under over, where
           10-/ is 10 with -/; and a held seeded form, (10 f/)', where
           10 f/' is the seed with both adverbs */
        mprintf("%s(",s); kprint_(wf,"","",s0); mprintf(")%s%s",avp,e);
        break;
      }
      if(0xc0==s(wf)) {
        char vc=' ';
        u32 c=ck(wf)%32;
        if(c<strlen(P)) vc=P[c];
        mprintf("%s%c%s%s",s,vc,avp,e);
      } else {
        /* noun operand (e.g. 5'): print the operand then the av suffix,
           rather than blanking it to a space.  A dict is delimited: its
           spelling opens with the . verb, which would take the adverb. */
        if(0x80==s(wf)) { mprintf("%s(",s); kprint_(wf,"","",s0); mprintf(")%s%s",avp,e); }
        else {
          kprint_(wf,s,"",s0);
          mprintf("%s%s",avp,e);
        }
      }
      break;
    }
    case 0xc3:
      /* Issue #2 Pass 6 cleanup: pf[3] is valence now, not av. */
      px=px(x);
      mprintf("%s%s%s",s,(char*)px(px[0]),e);
      break;
    /* 0xc4 retired in Pass 4 -- replaced by 0xd9. */
    case 0xc5:
      px=px(x);
      K f=px[0]; K *pff=px(f);
      K av=px[1];
      if(n(av)) {
        mprintf("%s(",s);
        i(n(f),pvmember(pff,n(f),i))
        mprintf(")%s%s",(char*)px(av),e);
      }
      else {
        mprintf("%s",s);
        i(n(f),
          /* A fixed-left dyad immediately after monadic - needs an explicit
             value boundary.  `-(2+)` reparses as composition; `-2+`
             reparses as a negative literal followed by +.  That is the
             spelling when the minus is the first member; after another member
             the parentheses are an argument (abs-(2+) is a type error) and
             pvmember sets the number off with a space: abs- 2+ .  A NESTED
             composition member likewise: flat `{x}<2+` re-parses as the
             bare train (dyadic < reading); `{x}(<2+)` re-parses as the
             value juxtaposition that built it.  Other train adjacency is
             already unambiguous and keeps its established compact display.
             A value standing in the train is pvmember's to delimit. */
          if(i && (0xc5==s(pff[i])
                   || (1==i && 0xd0==s(pff[i]) && 0xc0==s(pff[i-1])
                       && 2==ck(pff[i-1])%32))) {
            mprintf("("); kprint_(pff[i],"","",""); mprintf(")");
            pvapply(pff,n(f),i,2);
          }
          else pvmember(pff,n(f),i);
        )
        mprintf("%s",e);
      }
      break;
    case 0xc6: mprintf("%s%s%s",s,*BMONAD[ik(x)].nm,e); break; /* int-index -> name */
    case 0xc7: mprintf("%s%s%s",s,*BDYAD[ik(x)].nm,e); break;
    case 0xc9: mprintf("%s%s%s",s,sk(x),e); break;
    case 0xca: mprintf("%s%s%s",s,sk(x),e); break;
    case 0xcb: mprintf("%s%s%s",s,sk(x),e); break;
    case 0xcc: mprintf("%s%s%s",s,sk(x),e); break;
    case 0xce: mprintf("%s%c:%s",s,ck(x),e); break;
    case 0xdc: { K *pw=px(x); mprintf("%s%s%s",s,sk(pw[2]),e); } break;
    case 0xd0:
      px=px(x);
      /* Preserve familiar operand-first projection spelling, but delimit a
         function-valued left operand when its own spelling has no boundary.
         Without the parentheses `(2+),` (a projection) collides with `2+,`
         (a train).  Lambdas and bracket projections are self-delimiting, so
         `{x}+` and `+[;2],` remain the compact, round-trippable spellings. */
      if(px[0] && ISF(px[0]) && 0xc3!=s(px[0]) && 0xd9!=s(px[0])) {
        mprintf("%s(",s); kprint_(px[0],"","",s0); mprintf(")");
        pd0verb(px[1],e,s0);
      }
      else {
        pv(px[0],s,"",s0);
        size_t at=mlen();
        pd0verb(px[1],e,s0);
        pjoin(at);
      }
      break;
    case 0xd1: mprintf("%s%s%s",s,sk(x),e); break;
    case 0xd2: mprintf("%s%s%s",s,sk(x),e); break;
    case 0xd3: mprintf("%s%s%s",s,sk(x),e); break;
    case 0xd7:
      px=px(x);
      /* A numeric seed before a numeric data verb would read back as one
         vector, 2 1 2 0/ for the count 2 and the list 1 2 0; delimit the
         list: 2(1 2 0)/. */
      if(0xda==s(px[1]) && !s(px[0]) && !s(((K*)px(px[1]))[0])) {
        K *pw=px(px[1]); K sd=px[0], dv=pw[0];
        i8 ts=T(sd)<0?-T(sd):T(sd), td=T(dv)<0?-T(dv):T(dv);
        if((1==ts||2==ts||8==ts||9==ts) && (1==td||2==td||8==td||9==td)) {
          char *avp=(T(pw[1])==-3 && n(pw[1])>0) ? (char*)px(pw[1]) : "";
          pv(sd,s,"",s0);
          mprintf("("); kprint_(dv,"","",s0); mprintf(")%s%s",avp,e);
          break;
        }
      }
      pv(px[0],s,"",s0);
      { size_t at=mlen(); kprint_(px[1],"",e,s0); pjoin(at); }
      break;
    case 0xd9:
      px=px(x);
      kprint_(px[0],s,"",s0);
      mprintf("[");
      {
        K g2=px[1]; K *pg2=px(g2);
        i(n(g2),kprint_(pg2[i],"","",s0);if(i<n(g2)-1) mprintf(";"))
      }
      mprintf("]");
      mprintf(e);
      break;
    case 0x80:
      mprintf("%s.",s);
      s2=xmalloc(2+strlen(s0));
      sprintf(s2,"%s ",s0);
      px=px(x);
      K g=px[2]; px[2]=null;
      /* hide the hash-index slot (dict.c) from the transpose, like the
         capacity above; the transpose copies, so trimming is safe */
      u64 n0=n(b(48)&x); if(n0>3) n(b(48)&x)=3;
      K y=k(1,0,k_(b(48)&x)); /* transpose */
      if(n0>3) n(b(48)&x)=n0;
      if(E(y)) { if(y<EMAX) y=kerror(E[y]); kprint_(y,"kprint: ",e,s2); }
      else kprint_(y,"",e,s2);
      px[2]=g;
      xfree(s2);
      _k(y);
      break;
    case 0x82: mprintf("%s::%s",s,e); break;
    case 0x84:;
      i32 ee=0;
      if(strcmp(sk(x),"abort")) {
        i(EMAX,if(!strcmp(sk(x),E[i])) { ee=1; break; })
        if(ee) fprintf(stderr,"%s%s error%s",s,sk(x),e);
        else fprintf(stderr,"%s%s%s",s,sk(x),e);
      }
      break;
    case 0x85: mprintf("%s%s%s",s,(char*)px(x),e); break;
    case 0:
      switch(tx) {
      case  1: pi(x,s,e); break;
      case  2: pf(x,s,e); break;
      case  3: pc(x,s,e); break;
      case  4: ps(x,s,e); break;
      case  6: case 10: mprintf("%s%s",s,e); break;
      case  8: pj(x,s,e); break;
      case  9: pe(x,s,e); break;
      case -1: pia(x,s,e); break;
      case -2: pfa(x,s,e); break;
      case -8: pja(x,s,e); break;
      case -9: pea(x,s,e); break;
      case -3: pca(x,s,e); break;
      case -4: psa(x,s,e); break;
      case  0:
        if(nx==1) {
          px=px(x);
          char *s2=xmalloc(2+strlen(s0));
          sprintf(s2,"%s ",s0);
          mprintf("%s,",s);
          if(sp==sm) { stack=xrealloc(stack,sizeof(SF)*(sm*=2)); }
          stack[sp++] = (SF){ px[0], xstrdup(""), xstrdup(e), s2 };
        }
        else {
          i32 a=1;
          px=px(x);
          i8 t;
          u64 ncv=0;
          mprintf("%s(",s);
          char *s2=xmalloc(2+strlen(s0));
          sprintf(s2,"%s ",s0);
          i(nx,t=T(px[i]);if(px[i]&&!s(px[i])&&t<=0&&t!=-3&&n(px[i])){a=0;break;}) /* (1;2.0;"asdf") */
          i(nx,t=T(px[i]);if(!s(px[i])&&t==-3)++ncv); if(nx==ncv) a=0; /* ("asdf";"asdf") */
          i(nx,if(px[i]&&0x80==s(px[i])&&n(((K*)px(px[i]))[0])){a=0;break;}) /* .,(`a;1) */

          char *e2=xmalloc(2+strlen(e));
          sprintf(e2,")%s",e);
          if(sp==sm) { stack=xrealloc(stack,sizeof(SF)*(sm*=2)); }
          stack[sp++] = (SF){ 0, xstrdup(""), e2, xstrdup(s2) };

          if(a) {
            for(i64 i=nx-1;i>=0;--i) {
              if(sp==sm) { stack=xrealloc(stack,sizeof(SF)*(sm*=2)); }
              stack[sp++] = (SF){ px[i], xstrdup(""), xstrdup((u64)i==nx-1?"":";"), xstrdup(s2) };
            }
          }
          else {
            for(i64 i=nx-1;i>=0;--i) {
              if(sp==sm) { stack=xrealloc(stack,sizeof(SF)*(sm*=2)); }
              stack[sp++] = (SF){ px[i], i?xstrdup(s2):xstrdup(""), xstrdup((u64)i==nx-1?"":"\n"), xstrdup(s2) };
            }
          }
          xfree(s2);
        }
        break;
      } break;
    }
    if(s) xfree(s);
    if(e) xfree(e);
    if(s0) xfree(s0);
  }
  xfree(stack);
  --d;
  return mbuffer();
}

int kprint_deep;

void kprint(K x, char *s, char *e, char *s0) {
  mreset();
  const char *t=kprint_(x,s,e,s0);  /* human channel: elided "..." display is
                                       fine here; only 5: (fivecolon1) turns
                                       kprint_deep into a stack error */
  size_t n=strlen(t);
  size_t m=n/4096;
  size_t i;
  for(i=0;i<m;++i)  {
    fwrite(t,1,4096,stdout);
    t+=4096;
    if(STOP) { STOP=0; fputs("\n",stdout); fprintf(stderr,"stop\n"); _k(x); return; }
  }
  fputs(t,stdout);
  _k(x);
}

i32 kreserved(char *p) {
  u32 s=rslot(p);
  while(RHASH[s]) { if(RHASH[s]==p) return 1; s=(s+1)&(RHN-1); }
  return 0;
}

/* the value a reserved name denotes -- exactly what the lexer emits for the
   name (lex.c reserved()) and what .r maps it to (scope_init).  null for nul,
   0 when the name is not reserved. */
K kreserved_val(char *p) {
  u64 sub; int bi;
  if(p==R_NUL) return null;
  if((bi=bi_lookup(p,&sub))>=0) return t(1,st(sub,bi));
  if(p==R_DO) return t(4,st(0xd1,p));
  if(p==R_WHILE) return t(4,st(0xd2,p));
  if(p==R_IF) return t(4,st(0xd3,p));
  if(p==R_DV||p==R_DI||p==R_EP||p==R_CHOOSE||p==R_ROUND) return t(4,st(0xca,p));
  if(p==R_GTIME||p==R_LTIME||p==R_TL||p==R_INV) return t(4,st(0xc9,p));
  if(p==R_SSR) return t(4,st(0xcb,p));
  return 0;
}

/* A postfix adverb changes the valence of the callable it derives.  Both
   0xda wrappers and the legacy adverb slot on 0xc5 compositions use the
   same rule. */
static K val_apply_adverbs(K f,K wav) {
  char *avp=(T(wav)==-3&&n(wav)>0)?(char*)px(wav):"";
  i32 vn;
  /* A data value under over or scan is a monad: v/x indexes to a fixed
     point.  It had no valence, so nothing that asks for one before applying
     (each over a held v/, a while test) could use it. */
  if((!s(f)||0x80==s(f)) && f>=20 && ('/'==*avp||'\\'==*avp)) vn=1;
  else {
    K vf=val(f);
    if(E(vf)) return vf;
    vn=ik(vf);
    _k(vf);
  }
  for(int i=0;avp[i];++i) {
    if(avp[i]=='\'') ; /* each preserves valence */
    else if(avp[i]=='/'||avp[i]=='\\') vn=(vn>=2)?2:1;
  }
  if(vn<1) vn=1;
  return t(1,vn);
}

K val(K x) {
  K r,*px;
  i32 n;
  static i32 dd=0;
  if(x<20) return 2;  /* primitive */
  /* 0xda/0xc5/0xd9 recurse (via val_apply_adverbs and directly); nested
     compositions can be built to any depth, including from db/IPC input */
  if(++dd>maxr || (!(dd&7)&&stack_low())) { --dd; return KERR_STACK; }
  switch(s(x)) {
  case 0xc0: r=t(1,2); break;
  case 0xda: { /* (f;av) modified-verb wrapper, Issue #2 Pass 5
                  step 2.  Compute valence by peeling av left-to-
                  right over the inner's valence:
                    "'" (each)        preserves valence,
                    "/" (over/fold)   collapses to 1 (val=1) or 2
                                      (val>=2; over accepts seed),
                    "\" (scan)        same as "/"
                  This lets val({x+y*z}') = 3 and
                  val(f/) = 2 (with optional seed).  Pre-Pass 5
                  this was hardcoded to 2 regardless of inner;
                  the rebuild paths don't read val(0xda) on a
                  hot path so the recurse is safe. */
    K *pw=px(x);
    r=val_apply_adverbs(pw[0],pw[1]);
    break;
  }
  case 0xc3: px=px(b(48)&x); n=FN_VALENCE(px[3]); r=t(1,n?n:1); break;  /* val[{}] = 1 */
  case 0xc5: { /* composition: the rightmost member receives the arguments;
                  every member before it is applied monadically by fc(). */
    K *pw=px(x); K fs=pw[0];
    if(T(fs)>0||!n(fs)) { r=KERR_TYPE; break; }
    K *pfs=px(fs);
    r=val_apply_adverbs(pfs[n(fs)-1],pw[1]);
    break;
  }
  case 0xc6: r=t(1,1); break;
  case 0xc7: r=t(1,2); break;
  case 0xc9: r=t(1,1); break;
  case 0xca: r=t(1,2); break;
  case 0xcb: r=t(1,3); break;
  case 0xcc: r=t(1,2); break;
  case 0xcd: r=t(1,2); break;
  case 0xce: r=t(1,1); break;
  case 0xcf: r=t(1,2); break;
  case 0xdc: { px=px(x); i32 v=ik(px[1]); r=t(1,(u32)(v<1?1:v)); } break;
  case 0xd0: r=t(1,1); break;
  case 0xd7: r=t(1,1); break;
  case 0xd9: { /* (f;args) projection wrapper, Issue #2 Pass 3a.
                  val((f;args)) = max(val(f) - nb, ni, 1) where:
                    nb = count of bound (non-inull) entries in args,
                    ni = count of inull entries in args.
                  The ni floor matters for primitives where val(f)
                  understates the slot count (e.g. val(@K)=2 but
                  @[;;] really has 3 holes -- amend's 3-/4-arg
                  forms). The max(..,1) clamp matches builtin/0xc8
                  single-slot behavior. */
    K *pw=px(x); K wargs=pw[1];
    K vf=val(pw[0]); if(E(vf)) { r=vf; break; }
    i32 vn=ik(vf); _k(vf);
    K *pw1=px(wargs);
    i32 nb=0, ni=0;
    i(n(wargs),if(pw1[i]==inull)++ni;else++nb)
    i32 rem=vn-nb;
    if(rem<ni) rem=ni;
    if(rem<1) rem=1;
    r=t(1,rem);
    break;
  }
  case 0x82: r=t(1,2); break;
  default: r=KERR_TYPE;
  }
  --dd;
  return r;
}

static K kamendi3v(K d, K i, K f);
static K amend_snapshot(K r);
static K amend_fe(K f, K a, K x, char *av);
static K kamendi3d(K d, K i, K f) {
  K r,e,*pdu,v,*pv,p=0,t;
  i8 ti; char **pis,*s;
  typedef struct { K i; u64 j; } sf;
  i32 sm=32,sp=0;
  sf *stack=0;
  static int dd=0;
  if(++dd>maxr || (!(dd&7)&&stack_low())) { e=KERR_STACK; goto cleanup; }

  ti=T(i);

  if(s(i)) { e=KERR_TYPE; goto cleanup; }
  if(ti!=4 && ti!=-4 && ti!=6 && ti!=0) { e=KERR_TYPE; goto cleanup; }
  if(d==ktree && i==null) { e=KERR_RESERVED; goto cleanup; }
  if(d==ktree && ti==4 && strlen(sk(i))==1 && strcmp(sk(i),"k")) { e=KERR_RESERVED; goto cleanup; }

  pdu=px(d);
  switch(ti) {
  case  4:
    if(0x80!=s(d)) { e=KERR_TYPE; goto cleanup; }
    s=sk(i);
    if(!strlen(s)) { e=KERR_DOMAIN; goto cleanup; }
    t=dget(d,s);if(!t)t=null;
    r=amend_fe(k_(f),0,t,0);EC(r);
    e=dset(d,s,r); _k(r); if(E(e)) goto cleanup;
    break;
  case -4:
    if(0x80!=s(d)) { e=KERR_TYPE; goto cleanup; }
    pis=px(i);
    i(n(i),if(!strlen(pis[i])) { e=KERR_DOMAIN; goto cleanup; })
    for(u64 j=0;j<n(i);++j) {
      t=dget(d,pis[j]); if(!t)t=null;
      r=amend_fe(k_(f),0,t,0);EC(r);
      e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
    }
    break;
  case  6:
    if(0x80==s(d)) {
      v=pdu[1]; pv=px(v);
      i(n(v),r=amend_fe(k_(f),0,k_(pv[i]),0);EC(r);_k(pv[i]);pv[i]=r)
    }
    else if(s(d)) { e=KERR_TYPE; goto cleanup; }
    else if(T(d)<=0 &&n(d)) d=kamendi3v(d,k_(i),k_(f));
    else if(T(d)>0) { e=KERR_TYPE; goto cleanup; }
    break;
  case 0: {
    stack=xmalloc(sizeof(sf)*sm);
    stack[sp++]=(sf){i,0};
    while(sp) {
      sf *pf=&stack[sp-1];
      K i_=pf->i;
      K *piu=px(i_);
      while(pf->j<n(i_)) {
        K k=piu[pf->j++];
        if(s(k)) { e=KERR_TYPE; goto cleanup; }
        if(T(k)==0) {
          if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
          stack[sp++]=(sf){k,0};
          goto continue_outer;
        }
        else if(T(k)==4) {
          t=dget(d,sk(k)); if(!t) t=null;
          r=amend_fe(k_(f),0,t,0); EC(r);
          e=dset(d,sk(k),r); _k(r); if(E(e)) goto cleanup;
        }
        else if(T(k)==-4) {
          char **ks=px(k);
          for(u64  m=0;m<n(k);++m) {
            if(!strlen(ks[m])) { e=KERR_DOMAIN; goto cleanup; }
            t=dget(d,ks[m]); if(!t) t=null;
            r=amend_fe(k_(f),0,t,0); EC(r);
            e=dset(d,ks[m],r); _k(r); if(E(e)) goto cleanup;
          }
        }
        else if(k==null) {
          d=kamendi3d(d,k,k_(f));
          if(E(d)) { e=d; goto cleanup; }
        }
        else { e=KERR_TYPE; goto cleanup; }
      }
      --sp;
    continue_outer:;
    }
    xfree(stack);
    break;
  }
  default: _k(d); d=KERR_TYPE;
  }
  _k(i); _k(f);
  --dd;
  return knorm(d);
cleanup:
  --dd;
  if(stack) xfree(stack);
  if(p) _k(p);
  _k(d); _k(i); _k(f);
  return e;
}

static K kamendi3v(K d, K i, K f) {
  i32 *pii=0;
  K r,e,t,*pdu=0;
  i8 td,ti;
  typedef struct { K i; u64 j; } sf;
  i32 sm=32,sp=0;
  sf *stack=0;
  static int dd=0;
  if(++dd>maxr || (!(dd&7)&&stack_low())) { e=KERR_STACK; goto cleanup; }

  td=T(d);
  ti=T(i);
  if(s(i)) { e=KERR_TYPE; goto cleanup; }
  if(s(d)) { e=KERR_TYPE; goto cleanup; }

  switch(ti) {
  case  1: if(ik(i)<0||(K)ik(i)>=n(d)) { e=KERR_INDEX; goto cleanup; } break;
  case -1: pii=px(i); i(n(i),if(pii[i]<0||(K)pii[i]>=n(d)) { e=KERR_INDEX; goto cleanup; }) break;
  case  8: if(jk(i)<0||(u64)jk(i)>=n(d)) { e=KERR_INDEX; goto cleanup; } break;
  case -8: { i64 *pij=px(i); i(n(i),if(pij[i]<0||(u64)pij[i]>=n(d)) { e=KERR_INDEX; goto cleanup; }) } break;
  case  6: if(!n(d)) { _k(i); _k(f); --dd; return d; }
  }

  if(td) { t=kmix(d); EC(t); _k(d); d=t; }
  pdu=px(d);
  switch(ti) {
  case  1: r=amend_fe(k_(f),0,k_(pdu[ik(i)]),0); EC(r); _k(pdu[ik(i)]); pdu[ik(i)]=r; break;
  case -1: i(n(i),r=amend_fe(k_(f),0,k_(pdu[pii[i]]),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r) break;
  case  8: { i64 k=jk(i); r=amend_fe(k_(f),0,k_(pdu[k]),0); EC(r); _k(pdu[k]); pdu[k]=r; } break;
  case -8: { i64 *pij=px(i); i(n(i),r=amend_fe(k_(f),0,k_(pdu[pij[i]]),0); EC(r); _k(pdu[pij[i]]); pdu[pij[i]]=r) } break;
  case  6: i(n(d),r=amend_fe(k_(f),0,k_(pdu[i]),0); EC(r); _k(pdu[i]); pdu[i]=r) break;
  case  0: {
    stack=xmalloc(sizeof(sf)*sm);
    stack[sp++]=(sf){i,0};
    while(sp) {
      sf *pf=&stack[sp-1];
      K i_=pf->i;
      K *piu=px(i_);
      while(pf->j<n(i_)) {
        K i2=piu[pf->j++];
        GK_WORK(1);
        if(s(i2)) { e=KERR_TYPE; goto cleanup; }
        if(T(i2)==0) {
          if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
          stack[sp++]=(sf){i2,0};
          goto continue_outer;
        }
        else if(T(i2)==1) {
          i32 k=ik(i2);
          if((K)k>=n(d)) { e=KERR_INDEX; goto cleanup; }
          r=amend_fe(k_(f),0,k_(pdu[k]),0); EC(r);
          _k(pdu[k]); pdu[k]=r;
        }
        else if(T(i2)==-1) {
          i32 *pxi=px(i2);
          for(u64 j=0;j<n(i2);++j) {
            i32 k=pxi[j];
            if((K)k>=n(d)) { e=KERR_INDEX; goto cleanup; }
            r=amend_fe(k_(f),0,k_(pdu[k]),0); EC(r);
            _k(pdu[k]); pdu[k]=r;
          }
        }
        else if(T(i2)==8) {
          i64 k=jk(i2);
          if(k<0||(u64)k>=n(d)) { e=KERR_INDEX; goto cleanup; }
          r=amend_fe(k_(f),0,k_(pdu[k]),0); EC(r);
          _k(pdu[k]); pdu[k]=r;
        }
        else if(T(i2)==-8) {
          i64 *pxj=px(i2);
          for(u64 j=0;j<n(i2);++j) {
            i64 k=pxj[j];
            if(k<0||(u64)k>=n(d)) { e=KERR_INDEX; goto cleanup; }
            r=amend_fe(k_(f),0,k_(pdu[k]),0); EC(r);
            _k(pdu[k]); pdu[k]=r;
          }
        }
        else if(T(i2)==6) {
          for(u64 j=0;j<n(d);++j) {
            r=amend_fe(k_(f),0,k_(pdu[j]),0); EC(r);
            _k(pdu[j]); pdu[j]=r;
          }
        }
        else { e=KERR_TYPE; goto cleanup; }
      }
      --sp;
  continue_outer:;
    }
    xfree(stack);
    break;
  }
  default: _k(d); d=KERR_TYPE;
  }
  _k(i); _k(f);
  --dd;
  return knorm(d);
cleanup:
  --dd;
  if(stack) xfree(stack);
  _k(d); _k(i); _k(f);
  return e;
}


/* nul as the target of an amend is the empty dict, at every level of a path.
   An undefined name reads as nul, so this is what makes
     u[`a]:5   u[`a;`b]:5   u[`a],:5   @[`u;`a;:;5]   .[`u;`a`b;:;5]
   all build u, and what makes a key that is not there yet behave the same
   anywhere in a path (its old value, where a function sees it, is nul).  A
   target that comes out with nothing put in is still nul, not an empty dict:
   @[nul;();:;9] is nul.  Any other index into nul is an index into an empty
   dict (.[nul;0;:;9] is a type error; it used to give 9).  The rule lived in
   some of the forms only -- d[`a]:v and .[d;`a;:;v] made the dict,
   @[d;`a;:;v] was a rank error and .[d;`a`b;:;v] a type error (t839). */
/* Amend through a symbol handle (@[`v;..], .[`d.a;..], .[`.k.d.a;..]): the
   handle's value is fetched, amended, and assigned back, as if by name -- the
   same for a relative and an absolute handle.  hget/hput are the two ends,
   shared by the four entry points below (t838).

   A value nothing else holds is amended where it stands.  That is all an
   absolute handle used to count on: its result was dropped, never assigned.
   So an amend that made a new object -- the whole value replaced or grown, a
   type change, an undefined target (.[`.k.q.r;();:;9]) -- reported success and
   stored nothing; and on a value something else held too, dot amend changed
   that holder as well (w:v; .[`.k.v;0;:;9] changed w) while at amend copied
   and then dropped the copy.

   hget returns the value to amend, owned by the caller (nul for a handle that
   names nothing; a copy error comes back as the value).  *own is the fetched
   object when it is amended where it stands, else 0. */
static K hget(K h, K *own) {
  K d=scope_get(scope_home(),h);  /* the fn's namespace, not the caller's */
  *own=0;
  if(E(d)) return null;
  if(T(d)<=0 && 1<((ko*)(b(48)&d))->r) {
    /* something else holds it too: amend a copy -- except the root and the
       directories on the current path, which every scope holds and which
       cannot be replaced (scope_set_), only amended as they stand */
    if(!(0x80==s(d) && scope_onpath(sk(h)))) { K c=kcp(d); _k(d); return c; }
  }
  *own=d;
  return d;
}
/* stores the result r (consumed) under the handle and returns the handle.
   own is hget's: through an absolute handle a result that is still that
   object is already where it belongs, so nothing is assigned -- the root and
   the current directory cannot be assigned at all.  Everything else is
   assigned, and a
   refused assignment (a text that is not a name, a reserved name, replacing
   the current directory) is the error. */
static K hput(K h, K r, K own) {
  char *n=sk(h);
  K p;
  if(r==own && ('.'==*n||!*n)) { _k(r); if(nwatch) watch_fire_fq(n); return h; }
  p=scope_set(scope_home(),h,r); if(E(p)) return p;
  _k(p);
  return h;
}

K kamendi3(K d, K i, K f) {
  K r,e,sym=0,own=0,t,*prk;
  int wn=0;

  if(d==inull||i==inull||f==inull) {
    K args=tn(0,3); K *pa=px(args);
    pa[0]=kcp(d); if(E(pa[0])) { e=pa[0]; _k(args); goto cleanup; }
    pa[1]=kcp(i); if(E(pa[1])) { e=pa[1]; _k(args); goto cleanup; }
    pa[2]=!f?inull:f<256?t(1,st(0xc0,f+32)):kcp(f); if(E(pa[2])) { e=pa[2]; _k(args); goto cleanup; }
    args=st(0x81,args);
    K g=t(1,st(0xc0,45)); /* @ */
    _k(d); _k(i); _k(f);
    return wrap_proj(g, args);
  }

  if(!d) { e=KERR_TYPE; goto cleanup; }
  if(!ISF(f)) { e=KERR_TYPE; goto cleanup; }
  if(4==T(d)&&!s(d)) { sym=d; d=hget(sym,&own); EC(d); }
  else if(T(d)<=0 && 1<((ko*)(b(48)&d))->r) { K d2=kcp(d); EC(d2); _k(d); d=d2; }

  if((s(d) && s(d)!=0x80 && !ISF(d))) { e=KERR_TYPE; goto cleanup; }

  if(T(d)==6) { d=dnew(); wn=1; }  /* nul is the empty dict (note above hget) */

  if(ISF(d) && 0xc0==s(f) && 32==ck(f)) { /* error trap */
    int e0=EFLAG; EFLAG=0;
    t=k(13,d,i); /* d@i */
    EFLAG=e0;
    r=tn(0,2); prk=px(r);
    if(t<EMAX) { prk[0]=t(1,1); prk[1]=tnv(3,strlen(E[t]),xmemdup(E[t],1+strlen(E[t]))); }
    else if(E(t)) { prk[0]=t(1,1); prk[1]=tnv(3,strlen(sk(t)),xmemdup(sk(t),1+strlen(sk(t)))); }
    else { prk[0]=t(1,0); prk[1]=t; }
    r=knorm(r);
    sym=0;  /* a trap amends nothing: @[`f;x;:] is the result of the call, and
               f is not assigned (it used to become that result) */
  }
  else if(ISF(d)) { e=KERR_RANK; goto cleanup; }
  else if(0x80==s(d)) r=kamendi3d(d,i,f);
  else if(T(d)<=0) r=kamendi3v(d,i,f);
  else { e=KERR_RANK; goto cleanup; }

  if(E(r)) return r;
  if(wn && dempty(r)) { _k(r); r=null; }  /* nothing was put in: still nul */
  if(sym) return hput(sym,r,own);
  else return r;
cleanup:
  _k(d); _k(i); _k(f);
  return e;
}

/* Alias guard for the value an amend STORES.  kamendi4v/kamendi4d mutate d's
 * slots in place (gated by k->r, so an unshared d needs no
 * copy) and they free the old slot BEFORE building the new value from y.
 * That is only safe while y cannot reach d -- but it can: `a[i]:.\`` stores
 * the live ktree, which contains a itself, so the kcp(y) that follows the
 * free walks back into a and reads the freed slot.
 * A fresh list can reach d too, via a held element: a[0]:(a;1).
 * Only a general list (T==0) or a subtyped value (dict/fn/tree) can hold refs
 * at all -- typed vectors and atoms cannot -- so snapshot exactly those, once,
 * before the first free.  Every store then reads a private y, and (as before)
 * they all see the SAME pre-amend value of y, not a progressively amended one.
 * Consumes y; returns the snapshot, or the kcp error (caller EC's it). */
static K amend_yalias(K y) {
  if(0x80==s(y) || (!s(y) && T(y)==0)) {
    K c=kcp(y); if(E(c)) return c;
    _k(y); return c;
  }
  return y;
}

static K kamendi4d(K d, K i, K f, K y) {
  i32 *pyi,b=0;
  K r,e,*pdu,*pyu,v,*pv,p=0,*pp,t;
  i64 *pyj;
  float *pye;
  double *pyf;
  i8 ti,ty,Ty; char *pyc,**pys,**pis,*s;
  typedef struct { K i,y; u64 j; } sf;
  i32 sm=32,sp=0;
  sf *stack=0;
  static int dd=0;

  if(++dd>maxr || (!(dd&7)&&stack_low())) { e=KERR_STACK; goto cleanup; }

  ti=T(i);
  ty=T(y);
  Ty=ty; if(s(y)) { if(!VST(y)) { e=KERR_TYPE; goto cleanup; } Ty=15; }
  if(s(i)) { e=KERR_TYPE; goto cleanup; }
  y=amend_yalias(y); EC(y);
  if(ti!=4 && ti!=-4 && ti!=6 && ti!=0) { e=KERR_TYPE; goto cleanup; }
  if(d==ktree && i==null) { e=KERR_RESERVED; goto cleanup; }
  if(d==ktree && ti==4 && strlen(sk(i))==1 && strcmp(sk(i),"k")) { e=KERR_RESERVED; goto cleanup; }
  if(f&&ck(f)!=':') b=1;

  pdu=px(d);
  switch(ti) {
  case  4:
    s=sk(i);
    if(!strlen(s)) { e=KERR_DOMAIN; goto cleanup; }
    if(b) { t=dget(d,s);if(!t)t=null; r=amend_fe(k_(f),t,k_(y),0);EC(r); }
    else { r=kcp(y); if(E(r)) { e=r; goto cleanup; } }
    e=dset(d,s,r); _k(r); if(E(e)) goto cleanup;
    break;
  case -4:
    pis=px(i);
    i(n(i),if(!strlen(pis[i])) { e=KERR_DOMAIN; goto cleanup; })
    switch(Ty) {
    case  1: case 2: case 3: case 4: case 6: case 8: case 9:
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,k_(y),0);EC(r); }
        else r=k_(y);
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    case 15:
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,k_(y),0);EC(r); }
        else { r=kcp(y); EC(r); }
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    case -1: pyi=px(y);
      if(n(i)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,t(1,(u32)pyi[j]),0);EC(r); }
        else r=t(1,(u32)pyi[j]);
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    case -2: pyf=px(y);
      if(n(i)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,t2(pyf[j]),0);EC(r); }
        else r=t2(pyf[j]);
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    case -3: pyc=px(y);
      if(n(i)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,t(3,(u8)pyc[j]),0);EC(r); }
        else r=t(3,(u8)pyc[j]);
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    case -4: pys=px(y);
      if(n(i)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,t(4,pys[j]),0);EC(r); }
        else r=t(4,pys[j]);
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    case -8: pyj=px(y);
      if(n(i)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,tj(pyj[j]),0);EC(r); }
        else r=tj(pyj[j]);
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    case -9: pye=px(y);
      if(n(i)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,te(pye[j]),0);EC(r); }
        else r=te(pye[j]);
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    case  0: pyu=px(y);
      if(n(i)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
      for(u64 j=0;j<n(i);++j) {
        if(b) { t=dget(d,pis[j]);if(!t)t=null;r=amend_fe(k_(f),t,k_(pyu[j]),0);EC(r); }
        else r=k_(pyu[j]);
        e=dset(d,pis[j],r); _k(r); if(E(e)) goto cleanup;
      }
      break;
    /* an unmatched Ty must ERROR: falling out of the switch returned the
       dict UNCHANGED with no error -- @[d;`a`b;:;10 20j] was a silent no-op
       until the -8/-9 arms above were added */
    default: e=KERR_TYPE; goto cleanup;
    } break;
  case  6:
    v=pdu[1]; pv=px(v);
    switch(Ty) {
    case -1: case -2: case -3: case -4: case -8: case -9: case 0:
      if(n(v)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
      p=kmix(y); EC(p);
      pp=px(p);
      if(b) i(n(p),r=amend_fe(k_(f),k_(pv[i]),k_(pp[i]),0);EC(r);_k(pv[i]);pv[i]=r)
      else i(n(p),_k(pv[i]);pv[i]=pp[i];pp[i]=0)
       _k(p);
      break;
    case 1: case 2: case 3: case 4: case 6: case 8: case 9:
      if(b) i(n(v),r=amend_fe(k_(f),k_(pv[i]),k_(y),0);EC(r);_k(pv[i]);pv[i]=r)
      else i(n(v),_k(pv[i]);pv[i]=k_(y))
      break;
    case 15:
      if(b) i(n(v),r=amend_fe(k_(f),k_(pv[i]),k_(y),0);EC(r);_k(pv[i]);pv[i]=r)
      else i(n(v),{K cpv=kcp(y);EC(cpv);_k(pv[i]);pv[i]=cpv;})
      break;
    default: e=KERR_TYPE; goto cleanup; /* see the ti==-4 default above */
    } break;
  case  0: {
    stack=xmalloc(sizeof(sf)*sm);
    stack[sp++]=(sf){i,y,0};
    while(sp) {
      sf *pf=&stack[sp-1];
      K i_=pf->i;
      K y_=pf->y;
      K *piu=px(i_);
      i8 Ty_=T(y_); if(s(y_)) { if(!VST(y_)) { e=KERR_TYPE; goto cleanup; } Ty_=15; }
      switch(Ty_) {
      case -1: pyi=px(y_);
        if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
        i(n(i_),d=kamendi4d(d,k_(piu[i]),k_(f),t(1,(u32)pyi[i]));EC(d))
        break;
      case -2: pyf=px(y_);
        if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
        i(n(i_),d=kamendi4d(d,k_(piu[i]),k_(f),t2(pyf[i]));EC(d))
        break;
      case -3: pyc=px(y_);
        if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
        i(n(i_),d=kamendi4d(d,k_(piu[i]),k_(f),t(3,(u8)pyc[i]));EC(d))
        break;
      case -4: pys=px(y_);
        if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
        i(n(i_),d=kamendi4d(d,k_(piu[i]),k_(f),t(4,pys[i]));EC(d))
        break;
      case -8: pyj=px(y_);
        if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
        i(n(i_),d=kamendi4d(d,k_(piu[i]),k_(f),tj(pyj[i]));EC(d))
        break;
      case -9: pye=px(y_);
        if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
        i(n(i_),d=kamendi4d(d,k_(piu[i]),k_(f),te(pye[i]));EC(d))
        break;
      case 1: case 2: case 3: case 4: case 6: case 8: case 9: case 15:
        while(pf->j<n(i_)) {
          K i2=piu[pf->j++];
          if(s(i2)) { e=KERR_TYPE; goto cleanup; }
          if(T(i2)==0) {
            if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
            stack[sp++]=(sf){i2,y_,0};
            goto continue_outer;
          }
          else {
            d=kamendi4d(d,k_(i2),k_(f),k_(y_));
            if(E(d)) { e=d; goto cleanup; }
          }
        }
        break;
      case 0:
        if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
        K *pyu=px(y_);
        while(pf->j<n(i_)) {
          K i2=piu[pf->j];
          K y2=pyu[pf->j++];
          if(s(i2)) { e=KERR_TYPE; goto cleanup; }
          if(T(i2)==0 && !s(y2) && T(y2)==0) {
            if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
            stack[sp++]=(sf){i2,y2,0};
            goto continue_outer;
          }
          else {
            d=kamendi4d(d,k_(i2),k_(f),k_(y2));
            if(E(d)) { e=d; goto cleanup; }
          }
        }
        break;
      default: { e=KERR_TYPE; goto cleanup; }
      }
      --sp;
continue_outer:;
    }
    xfree(stack);
    }
    break;
  default: _k(d); d=KERR_TYPE;
  }
  _k(i); _k(f); _k(y);
  --dd;
  return d;
cleanup:
  --dd;
  if(stack) xfree(stack);
  if(p) _k(p);
  _k(d); _k(i); _k(f); _k(y);
  return e;
}

#define ASSIGN_LOOP(N, IDXEXPR, LHS, RHS, RAW, EXPECTED, KNPACK) \
  for(u64 j=0;j<(N);++j) { \
    i64 idx=(IDXEXPR); \
    if(pdu) { \
      r=amend_fe(k_(f),k_(pdu[idx]),RHS,0); EC(r); \
      _k(pdu[idx]); pdu[idx]=r; \
    } \
    else { \
      r=amend_fe(k_(f),LHS,RHS,0); EC(r); \
      if(!s(r) && T(r)==EXPECTED) { RAW[idx]=KNPACK; _k(r); } \
      else { t=kmix(d); EC(t); _k(d); d=t; pdu=px(d); _k(pdu[idx]); pdu[idx]=r; \
      } \
    } \
  }
#define AMEND_CASE(PRE, N, IDXEXPR, LHS, RHS, RAW, EXPECTED, KNPACK, DIRECT) \
  PRE; \
  if(b) { ASSIGN_LOOP(N, IDXEXPR, LHS, RHS, RAW, EXPECTED, KNPACK); } \
  else { DIRECT; }

/* raw worker: recursive per-element calls skip knorm (a mixed-index amend
   re-normalizing the whole base per index is quadratic -- an AFL hang at
   183k indices); kamendi4v below normalizes once */
static K kamendi4v_(K d, K i, K f, K y) {
  i32 *pii=0,*pdi,*pyi,b=0;
  K r,e,t,*pdu=0,*pyu;
  i64 *pdj,*pyj;
  float *pde,*pye;
  double *pdf,*pyf;
  i8 td,ti,ty,Ty; char *pdc,**pds,*pyc,**pys;
  typedef struct { K i,y; u64 j; } sf;
  i32 sm=32,sp=0;
  sf *stack=0;
  static int dd=0;
  if(++dd>maxr || (!(dd&7)&&stack_low())) { e=KERR_STACK; goto cleanup; }
#ifdef FUZZING
  /* per-call charge bounds the recursive fan-out over a shared index surface
     (the iterative while(sp) loop below has its own per-node charge) */
  if(--gk_budget<0) { e=kerror("limit"); goto cleanup; }
#endif

  td=T(d);
  ti=T(i);
  ty=T(y);
  Ty=ty; if(s(y)) { if(!VST(y)) { e=KERR_TYPE; goto cleanup; } Ty=15; }
  if(s(i)) { e=KERR_TYPE; goto cleanup; }
  if(s(d)) { e=KERR_TYPE; goto cleanup; }
  /* Index type gate: a float, real or char index used to fall through the
     typed fast paths below -- their inner switch(ti) has no default -- and
     return d UNCHANGED, so @[1 1 1;1.0;:;0] silently did nothing (and so did
     `di` with a float index).  Reject them like plain indexing does
     (1 1 1@1.0 is a type error).  A symbol index is the same hole and the
     same error (1 1 1@`a is one too): it was left as a silent no-op, so
     @[v;`a;:;9], a deeper .[l;(0;`a);:;9] and the assignment v[`a]:5 all
     reported success and stored nothing (t839). */
  if(ti==2||ti==-2||ti==9||ti==-9||ti==3||ti==-3||ti==4||ti==-4) { e=KERR_TYPE; goto cleanup; }
  y=amend_yalias(y); EC(y);   /* y may reach d; d is amended in place */

  if(ti==-8 && n(d)<=(u64)INT32_MAX) {
    /* narrow a long index vector to int: the long-index branch below
       amends PER ELEMENT, re-walking the base each time -- quadratic
       whenever the value type forces a base retype (a[b-0j]:b-1.0 at
       777k elements was a fuzz hang); the int-index machinery is
       vectorized.  Indices are range-checked against n(d) here so the
       narrowing is lossless; >2^31 bases keep the per-element path. */
    u64 nn=n(i); i64 *pij=px(i);
    K ic=tn(1,nn); i32 *pic=px(ic);
    for(u64 z=0;z<nn;z++) {
      if(pij[z]<0||(u64)pij[z]>=n(d)) { _k(ic); e=KERR_INDEX; goto cleanup; }
      pic[z]=(i32)pij[z];
    }
    _k(i); i=ic; ti=-1; /* i is consumed by this function, so the swap is clean */
  }

  switch(ti) {
  case  1: if(ik(i)<0||(K)ik(i)>=n(d)) { e=KERR_INDEX; goto cleanup; } break;
  case -1: pii=px(i); i(n(i),if(pii[i]<0||(K)pii[i]>=n(d)) { e=KERR_INDEX; goto cleanup; }) break;
  }

  if(ti<=0 && Ty<=0 && n(i)!=n(y)) { e=KERR_LENGTH; goto cleanup; }

  if(f&&ck(f)!=':') b=1;

  if(ti==8||ti==-8) { /* long index into (possibly >2^31) vector */
    if(ti==-8) { /* long index vector: amend each position (reuses ti==8 base) */
      i64 *pij=px(i);
      if(Ty<=0) { i(n(i), d=kamendi4v_(d,tj(pij[i]),k_(f),xi_(y,i,Ty)); EC(d)) }
      else       { i(n(i), d=kamendi4v_(d,tj(pij[i]),k_(f),k_(y)); EC(d)) }
    }
    else { /* ti==8: single long position */
      i64 idx=jk(i);
      if(idx<0||(u64)idx>=n(d)) { e=KERR_INDEX; goto cleanup; }
      if(td&&abs(td)==abs(Ty)) {
        switch(td) {
        case -1: pdi=px(d);
          if(b) { r=amend_fe(k_(f),t(1,(u32)pdi[idx]),k_(y),0); EC(r); } else r=k_(y);
          if(!s(r) && T(r)==1) pdi[idx]=ik(r);
          else { t=kmix(d); EC(t); _k(d); d=t; pdu=px(d); pdu[idx]=r; }
          break;
        case -2: pdf=px(d);
          if(b) { r=amend_fe(k_(f),t2(pdf[idx]),k_(y),0); EC(r); } else r=k_(y);
          if(!s(r) && T(r)==2) { pdf[idx]=fk(r); _k(r); }
          else { t=kmix(d); EC(t); _k(d); d=t; pdu=px(d); _k(pdu[idx]); pdu[idx]=r; }
          break;
        case -8: pdj=px(d);
          if(b) { r=amend_fe(k_(f),tj(pdj[idx]),k_(y),0); EC(r); } else r=k_(y);
          if(!s(r) && T(r)==8) { pdj[idx]=jk(r); _k(r); }
          else { t=kmix(d); EC(t); _k(d); d=t; pdu=px(d); _k(pdu[idx]); pdu[idx]=r; }
          break;
        case -9: pde=px(d);
          if(b) { r=amend_fe(k_(f),te(pde[idx]),k_(y),0); EC(r); } else r=k_(y);
          if(!s(r) && T(r)==9) { pde[idx]=ek(r); _k(r); }
          else { t=kmix(d); EC(t); _k(d); d=t; pdu=px(d); _k(pdu[idx]); pdu[idx]=r; }
          break;
        case -3: pdc=px(d);
          if(b) { r=amend_fe(k_(f),t(3,(u8)pdc[idx]),k_(y),0); EC(r); } else r=k_(y);
          if(!s(r) && T(r)==3) pdc[idx]=ck(r);
          else { t=kmix(d); EC(t); _k(d); d=t; pdu=px(d); pdu[idx]=r; }
          break;
        case -4: pds=px(d);
          if(b) { r=amend_fe(k_(f),t(4,pds[idx]),k_(y),0); EC(r); } else r=k_(y);
          if(!s(r) && T(r)==4) pds[idx]=sk(r);
          else { t=kmix(d); EC(t); _k(d); d=t; pdu=px(d); pdu[idx]=r; }
          break;
        }
      }
      else {
        if(td) { t=kmix(d); EC(t); _k(d); d=t; }
        pdu=px(d);
        if(b) { r=amend_fe(k_(f),k_(pdu[idx]),k_(y),0); EC(r); _k(pdu[idx]); pdu[idx]=r; }
        else { K cpv=kcp2(y); EC(cpv); _k(pdu[idx]); pdu[idx]=cpv; }
      }
    }
  }
  else if(td&&ti&&abs(td)==abs(Ty)) {
    switch(td) {
    case -1: pdi=px(d);
      switch(ti) {
      case  1:
        if(b) { r=amend_fe(k_(f),t(1,(u32)pdi[ik(i)]),k_(y),0); EC(r); }
        else r=k_(y);
        if(!s(r) && T(r)==1) pdi[ik(i)]=ik(r);
        else {
          t=kmix(d); EC(t);
          _k(d); d=t; pdu=px(d); pdu[ik(i)]=r;
        }
        break;
      case -1:
        switch(Ty) {
        case  1: AMEND_CASE(/* */, n(i), pii[j], t(1,(u32)pdi[idx]), y, pdi, 1, ik(r), i(n(i), pdi[pii[i]]=y)); break;
        case -1: AMEND_CASE(pyi=px(y), n(i), pii[j], t(1,(u32)pdi[idx]), t(1,(u32)pyi[j]), pdi, 1, ik(r), i(n(i), pdi[pii[i]]=pyi[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      case  6:
        switch(Ty) {
        case  1: AMEND_CASE(/* */, n(d), j, t(1,(u32)pdi[idx]), y, pdi, 1, ik(r), i(n(d), pdi[i]=y)); break;
        case -1:
          if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
          AMEND_CASE(pyi=px(y), n(d), j, t(1,(u32)pdi[idx]), t(1,(u32)pyi[j]), pdi, 1, ik(r), i(n(d), pdi[i]=pyi[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      } break;
    case -2: pdf=px(d);
      switch(ti) {
      case  1:
        if(b) { r=amend_fe(k_(f),t2(pdf[ik(i)]),k_(y),0); EC(r); }
        else r=k_(y);
        if(!s(r) && T(r)==2) { pdf[ik(i)]=fk(r); _k(r); }
        else {
          t=kmix(d); EC(t);
          _k(d); d=t; pdu=px(d); _k(pdu[ik(i)]); pdu[ik(i)]=r;
        }
        break;
      case -1:
        switch(Ty) {
        case 2: AMEND_CASE(/* */, n(i), pii[j], t2(pdf[idx]), k_(y), pdf, 2, fk(r), i(n(i), pdf[pii[i]]=fk(y))); break;
        case -2: AMEND_CASE(pyf=px(y), n(i), pii[j], t2(pdf[idx]), t2(pyf[j]), pdf, 2, fk(r), i(n(i), pdf[pii[i]]=pyf[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      case  6:
        switch(Ty) {
        case 2: AMEND_CASE(/* */, n(d), j, t2(pdf[idx]), k_(y), pdf, 2, fk(r), i(n(d), pdf[i]=fk(y))); break;
        case -2:
          if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
          AMEND_CASE(pyf=px(y), n(d), j, t2(pdf[idx]), t2(pyf[j]), pdf, 2, fk(r), i(n(d), pdf[i]=pyf[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      } break;
    case -8: pdj=px(d);
      switch(ti) {
      case  1:
        if(b) { r=amend_fe(k_(f),tj(pdj[ik(i)]),k_(y),0); EC(r); }
        else r=k_(y);
        if(!s(r) && T(r)==8) { pdj[ik(i)]=jk(r); _k(r); }
        else {
          t=kmix(d); EC(t);
          _k(d); d=t; pdu=px(d); _k(pdu[ik(i)]); pdu[ik(i)]=r;
        }
        break;
      case -1:
        switch(Ty) {
        case 8: AMEND_CASE(/* */, n(i), pii[j], tj(pdj[idx]), k_(y), pdj, 8, jk(r), i(n(i), pdj[pii[i]]=jk(y))); break;
        case -8: AMEND_CASE(pyj=px(y), n(i), pii[j], tj(pdj[idx]), tj(pyj[j]), pdj, 8, jk(r), i(n(i), pdj[pii[i]]=pyj[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      case  6:
        switch(Ty) {
        case 8: AMEND_CASE(/* */, n(d), j, tj(pdj[idx]), k_(y), pdj, 8, jk(r), i(n(d), pdj[i]=jk(y))); break;
        case -8:
          if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
          AMEND_CASE(pyj=px(y), n(d), j, tj(pdj[idx]), tj(pyj[j]), pdj, 8, jk(r), i(n(d), pdj[i]=pyj[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      } break;
    case -9: pde=px(d);
      switch(ti) {
      case  1:
        if(b) { r=amend_fe(k_(f),te(pde[ik(i)]),k_(y),0); EC(r); }
        else r=k_(y);
        if(!s(r) && T(r)==9) { pde[ik(i)]=ek(r); _k(r); }
        else {
          t=kmix(d); EC(t);
          _k(d); d=t; pdu=px(d); _k(pdu[ik(i)]); pdu[ik(i)]=r;
        }
        break;
      case -1:
        switch(Ty) {
        case 9: AMEND_CASE(/* */, n(i), pii[j], te(pde[idx]), k_(y), pde, 9, ek(r), i(n(i), pde[pii[i]]=ek(y))); break;
        case -9: AMEND_CASE(pye=px(y), n(i), pii[j], te(pde[idx]), te(pye[j]), pde, 9, ek(r), i(n(i), pde[pii[i]]=pye[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      case  6:
        switch(Ty) {
        case 9: AMEND_CASE(/* */, n(d), j, te(pde[idx]), k_(y), pde, 9, ek(r), i(n(d), pde[i]=ek(y))); break;
        case -9:
          if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
          AMEND_CASE(pye=px(y), n(d), j, te(pde[idx]), te(pye[j]), pde, 9, ek(r), i(n(d), pde[i]=pye[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      } break;
    case -3: pdc=px(d);
      switch(ti) {
      case  1:
        if(b) { r=amend_fe(k_(f),t(3,(u8)pdc[ik(i)]),k_(y),0); EC(r); }
        else r=k_(y);
        if(!s(r) && T(r)==3) pdc[ik(i)]=ck(r);
        else {
          t=kmix(d); EC(t);
          _k(d); d=t; pdu=px(d); pdu[ik(i)]=r;
        }
        break;
      case -1:
        switch(Ty) {
        case 3: AMEND_CASE(/* */, n(i), pii[j], t(3,(u8)pdc[idx]), y, pdc, 3, ck(r), i(n(i), pdc[pii[i]]=y)); break;
        case -3: AMEND_CASE(pyc=px(y), n(i), pii[j], t(3,(u8)pdc[idx]), t(3,(u8)pyc[j]), pdc, 3, ck(r), i(n(i), pdc[pii[i]]=pyc[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      case  6:
        switch(Ty) {
        case 3: AMEND_CASE(/* */, n(d), j, t(3,(u8)pdc[idx]), y, pdc, 3, ck(r), i(n(d), pdc[i]=y)); break;
        case -3:
          if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
          AMEND_CASE(pyc=px(y), n(d), j, t(3,(u8)pdc[idx]), t(3,(u8)pyc[j]), pdc, 3, ck(r), i(n(d), pdc[i]=pyc[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      } break;
    case -4: pds=px(d);
      switch(ti) {
      case  1:
        if(b) { r=amend_fe(k_(f),t(4,pds[ik(i)]),k_(y),0); EC(r); }
        else r=k_(y);
        if(!s(r) && T(r)==4) pds[ik(i)]=sk(r);
        else {
          t=kmix(d); EC(t);
          _k(d); d=t; pdu=px(d); pdu[ik(i)]=r;
        }
        break;
      case -1:
        switch(Ty) {
        case 4: AMEND_CASE(/* */, n(i), pii[j], t(4,pds[idx]), y, pds, 4, sk(r), i(n(i), pds[pii[i]]=sk(y))); break;
        case -4: AMEND_CASE(pys=px(y), n(i), pii[j], t(4,pds[idx]), t(4,pys[j]), pds, 4, sk(r), i(n(i), pds[pii[i]]=pys[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      case  6:
        switch(Ty) {
        case 4: AMEND_CASE(/* */, n(d), j, t(4,pds[idx]), y, pds, 4, sk(r), i(n(d), pds[i]=sk(y))); break;
        case -4:
          if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
          AMEND_CASE(pys=px(y), n(d), j, t(4,pds[idx]), t(4,pys[j]), pds, 4, sk(r), i(n(d), pds[i]=pys[i])); break;
        default: _k(d); d=KERR_TYPE;
        } break;
      } break;
    }
  }
  else {
    if(td) { t=kmix(d); EC(t); _k(d); d=t; }
    pdu=px(d);
    switch(ti) {
    case  1:
      if(b) { r=amend_fe(k_(f),k_(pdu[ik(i)]),k_(y),0); EC(r); _k(pdu[ik(i)]); pdu[ik(i)]=r; }
      else { K cpv=kcp2(y); EC(cpv); _k(pdu[ik(i)]); pdu[ik(i)]=cpv; }
      break;
    case -1:
      switch(Ty) {
      case  1: case 2: case 3: case 4: case 6: case 8: case 9:
        if(b) { i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),k_(y),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r) }
        else { i(n(i),_k(pdu[pii[i]]); pdu[pii[i]]=k_(y)) }
        break;
      case 15:
        if(b) i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),k_(y),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r)
        else i(n(i),{K cpv=kcp(y);EC(cpv);_k(pdu[pii[i]]);pdu[pii[i]]=cpv;})
        break;
      case -1: pyi=px(y);
        if(b) i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),t(1,(u32)pyi[i]),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r)
        else i(n(i),_k(pdu[pii[i]]);pdu[pii[i]]=t(1,(u32)pyi[i]))
        break;
      case -2: pyf=px(y);
        if(b) i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),t2(pyf[i]),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r)
        else i(n(i),_k(pdu[pii[i]]);pdu[pii[i]]=t2(pyf[i]))
        break;
      case -8: pyj=px(y);
        if(b) i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),tj(pyj[i]),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r)
        else i(n(i),_k(pdu[pii[i]]);pdu[pii[i]]=tj(pyj[i]))
        break;
      case -9: pye=px(y);
        if(b) i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),te(pye[i]),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r)
        else i(n(i),_k(pdu[pii[i]]);pdu[pii[i]]=te(pye[i]))
        break;
      case -3: pyc=px(y);
        if(b) i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),t(3,(u8)pyc[i]),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r)
        else i(n(i),_k(pdu[pii[i]]);pdu[pii[i]]=t(3,(u8)pyc[i]))
        break;
      case -4: pys=px(y);
        if(b) i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),t(4,pys[i]),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r)
        else i(n(i),_k(pdu[pii[i]]);pdu[pii[i]]=t(4,pys[i]))
        break;
      case  0: pyu=px(y);
        if(b) i(n(i),r=amend_fe(k_(f),k_(pdu[pii[i]]),k_(pyu[i]),0); EC(r); _k(pdu[pii[i]]); pdu[pii[i]]=r)
        else i(n(i),{K cpv=kcp2(pyu[i]);EC(cpv);_k(pdu[pii[i]]);pdu[pii[i]]=cpv;})
        break;
      } break;
    case  6:
      switch(Ty) {
      case  1: case 2: case 3: case 4: case 6: case 8: case 9:
        if(b) { i(n(d),r=amend_fe(k_(f),k_(pdu[i]),k_(y),0); EC(r); _k(pdu[i]); pdu[i]=r) }
        else { i(n(d),_k(pdu[i]); pdu[i]=k_(y)) }
        break;
      case 15:
        if(b) i(n(d),r=amend_fe(k_(f),k_(pdu[i]),k_(y),0); EC(r); _k(pdu[i]); pdu[i]=r)
        else i(n(d),{K cpv=kcp(y);EC(cpv);_k(pdu[i]);pdu[i]=cpv;})
        break;
      case -1: pyi=px(y);
        if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
        if(b) i(n(d),r=amend_fe(k_(f),k_(pdu[i]),t(1,(u32)pyi[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
        else i(n(d),_k(pdu[i]);pdu[i]=t(1,(u32)pyi[i]))
        break;
      case -2: pyf=px(y);
        if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
        if(b) i(n(d),r=amend_fe(k_(f),k_(pdu[i]),t2(pyf[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
        else i(n(d),_k(pdu[i]);pdu[i]=t2(pyf[i]))
        break;
      case -8: pyj=px(y);
        if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
        if(b) i(n(d),r=amend_fe(k_(f),k_(pdu[i]),tj(pyj[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
        else i(n(d),_k(pdu[i]);pdu[i]=tj(pyj[i]))
        break;
      case -9: pye=px(y);
        if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
        if(b) i(n(d),r=amend_fe(k_(f),k_(pdu[i]),te(pye[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
        else i(n(d),_k(pdu[i]);pdu[i]=te(pye[i]))
        break;
      case -3: pyc=px(y);
        if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
        if(b) i(n(d),r=amend_fe(k_(f),k_(pdu[i]),t(3,(u8)pyc[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
        else i(n(d),_k(pdu[i]);pdu[i]=t(3,(u8)pyc[i]))
        break;
      case -4: pys=px(y);
        if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
        if(b) i(n(d),r=amend_fe(k_(f),k_(pdu[i]),t(4,pys[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
        else i(n(d),_k(pdu[i]);pdu[i]=t(4,pys[i]))
        break;
      case  0: pyu=px(y);
        if(n(d)!=n(y)) { e=KERR_LENGTH; goto cleanup; }
        if(b) i(n(d),r=amend_fe(k_(f),k_(pdu[i]),k_(pyu[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
        else i(n(d),{K cpv=kcp2(pyu[i]);EC(cpv);_k(pdu[i]);pdu[i]=cpv;})
        break;
      } break;
    case  0: {
      stack=xmalloc(sizeof(sf)*sm);
      stack[sp++]=(sf){i,y,0};
      while(sp) {
#ifdef FUZZING
        /* A shared (DAG) index surface re-walks each subtree along every path:
           exponential-but-finite (a converge/reshape builds one cheaply), an
           AFL hang.  Charge per node against the per-eval loop budget. */
        if(--gk_budget<0) { e=kerror("limit"); goto cleanup; }
#endif
        sf *pf=&stack[sp-1];
        K i_=pf->i;
        K y_=pf->y;
        K *piu=px(i_);
        i8 Ty_=T(y_); if(s(y_)) { if(!VST(y_)) { e=KERR_TYPE; goto cleanup; } Ty_=15; }
        switch(Ty_) {
        case -1: pyi=px(y_);
          if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          i(n(i_),d=kamendi4v_(d,k_(piu[i]),k_(f),t(1,(u32)pyi[i]));EC(d))
          break;
        case -2: pyf=px(y_);
          if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          i(n(i_),d=kamendi4v_(d,k_(piu[i]),k_(f),t2(pyf[i]));EC(d))
          break;
        case -3: pyc=px(y_);
          if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          i(n(i_),d=kamendi4v_(d,k_(piu[i]),k_(f),t(3,(u8)pyc[i]));EC(d))
          break;
        case -4: pys=px(y_);
          if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          i(n(i_),d=kamendi4v_(d,k_(piu[i]),k_(f),t(4,pys[i]));EC(d))
          break;
        case -8: pyj=px(y_);
          if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          i(n(i_),d=kamendi4v_(d,k_(piu[i]),k_(f),tj(pyj[i]));EC(d))
          break;
        case -9: pye=px(y_);
          if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          i(n(i_),d=kamendi4v_(d,k_(piu[i]),k_(f),te(pye[i]));EC(d))
          break;
        case 1: case 2: case 3: case 4: case 6: case 8: case 9: case 15:
          while(pf->j<n(i_)) {
            K i2=piu[pf->j++];
            if(s(i2)) { e=KERR_TYPE; goto cleanup; }
            if(T(i2)==0) {
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp++]=(sf){i2,y_,0};
              goto continue_outer;
            }
            else {
              d=kamendi4v_(d,k_(i2),k_(f),k_(y_));
              if(E(d)) { e=d; goto cleanup; }
            }
          }
          break;
        case 0:
          if(n(i_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          K *pyu=px(y_);
          while(pf->j<n(i_)) {
            K i2=piu[pf->j];
            K y2=pyu[pf->j++];
            if(s(i2)) { e=KERR_TYPE; goto cleanup; }
            if(T(i2)==0 && !s(y2) && T(y2)==0) {
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp++]=(sf){i2,y2,0};
              goto continue_outer;
            }
            else {
              d=kamendi4v_(d,k_(i2),k_(f),k_(y2));
              if(E(d)) { e=d; goto cleanup; }
            }
          }
          break;
        default: { e=KERR_TYPE; goto cleanup; }
        }
        --sp;
  continue_outer:;
      }
      xfree(stack);
      }
      break;
    default: _k(d); d=KERR_TYPE;
    }
  }
  _k(i); _k(f); _k(y);
  --dd;
  return d;
cleanup:
  --dd;
  if(stack) xfree(stack);
  _k(d); _k(i); _k(f); _k(y);
  return e;
}

static K kamendi4v(K d, K i, K f, K y) { return knorm(kamendi4v_(d,i,f,y)); }

K kamendi4(K d, K i, K f, K y) {
  K r,e,sym=0,own=0;
  int wn=0;

  if(d==inull||i==inull||f==inull||y==inull) {
    K args=tn(0,4); K *pa=px(args);
    pa[0]=kcp(d); if(E(pa[0])) { e=pa[0]; _k(args); goto cleanup; }
    pa[1]=kcp(i); if(E(pa[1])) { e=pa[1]; _k(args); goto cleanup; }
    pa[2]=!f?inull:f<256?t(1,st(0xc0,f+32)):kcp(f); if(E(pa[2])) { e=pa[2]; _k(args); goto cleanup; }
    pa[3]=kcp(y); if(E(pa[3])) { e=pa[3]; _k(args); goto cleanup; }
    args=st(0x81,args);
    K g=t(1,st(0xc0,45)); /* @ */
    _k(d); _k(i); _k(f); _k(y);
    return wrap_proj(g, args);
  }

  if(!d) { e=KERR_TYPE; goto cleanup; }
  if(!ISF(f)) { e=KERR_TYPE; goto cleanup; }
  if(!s(d) && 4==T(d)) { sym=d; d=hget(sym,&own); }
  /* value path: copy only when shared, like kamendi3.  r<=1 means our ref
     plus at most the binding/pack we consume or overwrite, so at-amend
     (always single-level, slot replacement only) can work in place. */
  else if(T(d)<=0 && 1<((ko*)(b(48)&d))->r) { K d2=kcp(d); _k(d); d=d2; }
  EC(d);

  if(T(d)==6) { d=dnew(); wn=1; }  /* nul is the empty dict (note above hget) */
  if(T(d)>0) { e=KERR_RANK; goto cleanup; }
  if((s(d)&&s(d)!=0x80)) { e=KERR_TYPE; goto cleanup; }

  if(0x80==s(d)) r=kamendi4d(d,i,f,y);
  else r=kamendi4v(d,i,f,y);

  if(E(r)) return r;
  if(wn && dempty(r)) { _k(r); r=null; }  /* nothing was put in: still nul */
  if(sym) return hput(sym,r,own);
  else return r;
cleanup:
  _k(d); _k(i); _k(f); _k(y);
  return e;
}

/* Self-reference guard for amend writes.  An amend's fe-result that is a
 * SHARED (r>0) container -- a dict (0x80) or a general list (type 0) -- may
 * alias the structure it is about to be stored into, e.g. .[`k;`a;{.k}] or
 * .[`x;0;{.k.x}] store the live namespace/list back into themselves, forming
 * a reference cycle the refcount GC can never reclaim (gk must never leak).
 * Snapshot it, mirroring the assign path's gcopy (scope_set_) and dset's
 * d==ktree copy rule.  With arbitrary list/dict nesting, copying any shared
 * container is the only sound rule; atoms and typed vectors hold no K refs so
 * can't cycle and are left alone (and must not be deref'd as ko -- check the
 * type before reading ->r).  Consumes r; returns the (possibly copied) value,
 * or a kcp error. */
static K amend_snapshot(K r) {
  if(E(r)) return r;
  if((0x80==s(r) || (!s(r) && T(r)==0)) && ((ko*)(b(48)&r))->r>0) {
    K c=kcp(r); _k(r); return c;
  }
  return r;
}

/* Every amend computes the value it stores via fe(); funnel them all through
 * here so the self-reference snapshot happens in exactly one place instead of
 * at ~50 scattered fe->store sites.  Consumes args like fe; returns the
 * snapshotted result (or an fe/kcp error, which amend_snapshot passes through). */
static K amend_fe(K f, K a, K x, char *av) {
#ifdef FUZZING
  /* Every amend element-application funnels through here (kamendi3v's flat and
     nested-index paths, kamendi3d, kamendi4v).  A huge or reshaped index
     surface drives millions of these from a SINGLE amend call, which the outer
     scan/loop's own per-iteration budget never reaches -- an AFL hang (fuzzer08
     2026-07-17: kamendi3v, the sibling kamendi4v already charges but this one
     did not).  Charge per application against the shared per-eval budget, the
     same way kamendi4v charges per node. */
  if(--gk_budget<0) { _k(f); _k(a); _k(x); return kerror("limit"); }
#endif
  K r=amend_snapshot(fe(f,a,x,av));
  gcache_clear();
  return r;
}

/* Descent privatization for the path-amend walkers.  Every stack frame's
   target is mutated in place (slot writes, dset, kamendi4v), so a child
   fetched from a parent slot must be exclusively ours before its frame
   runs: 1<r means someone besides the parent slot and this frame holds it
   (b:C 0 must not see .[`C;0 2;:;v]) -- amend a copy instead; the normal
   propagate writeback stores it into the parent slot.  Root frames are the
   entry functions' decision.  Rule: mutate-in-place is always gated by
   k->r.  Consumes t on success; on kcp error returns the error and leaves
   t owned by the caller (the frame, so cleanup frees it). */
static K amend_privatize(K t) {
  if((!s(t)||0x80==s(t)) && T(t)<=0 && 1<((ko*)(b(48)&t))->r) {
    K c=kcp(t); if(E(c)) return c;
    _k(t); return c;
  }
  return t;
}

static K kamend3_(K d, K i, K f) {
  K r,e,*pdu,t,i0,i2,*pv,keys;
  char **pk;
  typedef struct { K d,i,r,ri,p; u64 j; int wn,un; } sf;
  i32 sm=32,sp=0,*pi;
  sf *stack=0;
  static int dd=0;
  if(++dd>maxr || (!(dd&7)&&stack_low())) { e=KERR_STACK; goto cleanup; }

#define PROPAGATE_RESULT(x) do { \
    K pr_=(x); int un_=0; \
    if(pf->wn && dempty(pr_)) { _k(pr_); pr_=null; un_=1; } /* nothing was put in: still nul */ \
    if(sp == 1) { _k(pf->d); pf->d=pr_; break; } \
    sf *p=&stack[pf->p]; \
    _k(p->r); p->r=pr_; p->un=un_; \
  } while(0)

  if(T(i)<=0 && !n(i)) { /* amend entire */
    r=amend_fe(f,0,d,0);
    _k(i);
    --dd;
    return r;
  }
  /* if not amend entire, must be a list or dict */
  if(s(d)&&0x80!=s(d)) { e=KERR_TYPE; goto cleanup; }

  stack = xmalloc(sizeof(sf)*sm);
  stack[sp++] = (sf){k_(d), k_(i), 0, 0, 0, 0, 0, 0};

  while(sp) {
    sf *pf = &stack[sp-1];
    if(sp>1 && !pf->r && !pf->ri && !pf->j) { /* fresh child frame */
      K g=amend_privatize(pf->d);
      if(E(g)) { e=g; goto cleanup; }
      pf->d=g;
    }
    if(6==T(pf->d)) { pf->d=dnew(); pf->wn=1; }  /* nul is the empty dict (note above hget) */
    K d_ = pf->d;
    K i_ = pf->i;
    K r_ = pf->r;
    K ri_ = pf->ri;
    if(s(i_)) { e=KERR_TYPE; goto cleanup; }

    if(r_) {
      if(!ri_) {
        PROPAGATE_RESULT(k_(r_)); goto freeframe;
      }
      if(0x80 == s(d_)) {
        if(T(ri_) == 4) {
          if(!pf->un) (void)dset(d_, sk(ri_), r_);  /* nothing was put under the key: it is not made */
          PROPAGATE_RESULT(k_(d_)); goto freeframe;
        }
        else if(T(ri_) == -4) {
          pk=px(ri_);
          if(!pf->un) (void)dset(d_, pk[pf->j], r_);
          _k(pf->r); pf->r=0;
          if(++pf->j==n(ri_)) {
            PROPAGATE_RESULT(k_(d_)); goto freeframe;
          }
        }
      }
      else {
        pdu=px(d_);
        if(T(ri_) == 1) {
          _k(pdu[ik(ri_)]); pdu[ik(ri_)]=k_(r_);
          PROPAGATE_RESULT(k_(d_)); goto freeframe;
        }
        else if(T(ri_) == -1) {
          pi=px(ri_);
          _k(pdu[pi[pf->j]]); pdu[pi[pf->j]]=k_(r_);
          _k(pf->r); pf->r=0;
          if(++pf->j==n(ri_)) {
            PROPAGATE_RESULT(k_(d_)); goto freeframe;
          }
        }
        else if(T(ri_) == 8) {
          _k(pdu[jk(ri_)]); pdu[jk(ri_)]=k_(r_);
          PROPAGATE_RESULT(k_(d_)); goto freeframe;
        }
        else if(T(ri_) == -8) {
          i64 *pij=px(ri_);
          _k(pdu[pij[pf->j]]); pdu[pij[pf->j]]=k_(r_);
          _k(pf->r); pf->r=0;
          if(++pf->j==n(ri_)) {
            PROPAGATE_RESULT(k_(d_)); goto freeframe;
          }
        }
        else if(T(ri_) == 6) {
          _k(pdu[pf->j]); pdu[pf->j]=k_(r_);
          _k(pf->r); pf->r=0;
          /* a nul iterates the FRAME's list d_, not the outermost target d --
             comparing against n(d) only worked when the two lengths happened
             to coincide (e.g. every dict payload was 3 slots).  With unequal
             lengths it either stopped early (silently leaving the tail
             unamended) or overran into a spurious index error. */
          if(++pf->j==n(d_)) {
            PROPAGATE_RESULT(k_(d_)); goto freeframe;
          }
        }
      }
    }

    switch(T(d_)) {
    case -1: case -2: case -8: case -9: case -3: case -4:
      switch(T(i_)) {
      case  1:
        r=kamendi3v(k_(d_),k_(i_),k_(f)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case  8: /* long index into big typed vector */
        r=kamendi3v(k_(d_),k_(i_),k_(f)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case -1:
        if(n(i_)!=1) { e=KERR_RANK; goto cleanup; }
        i0=k(3,0,k_(i_)); EC(i0);
        r=kamendi3v(k_(d_),i0,k_(f)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case -8: /* 1-elt long path level into big typed vector */
        if(n(i_)!=1) { e=KERR_RANK; goto cleanup; }
        i0=k(3,0,k_(i_)); EC(i0);
        r=kamendi3v(k_(d_),i0,k_(f)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case  6:
        r=kamendi3v(k_(d_),k_(i_),k_(f)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case  0:
        if(n(i_)!=1) { e=KERR_RANK; goto cleanup; }
        i0=k(3,0,k_(i_)); EC(i0);
        r=kamendi3v(k_(d_),i0,k_(f)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      default: e=KERR_TYPE; goto cleanup;
      } break;
    case 0:
      if(0x80 == s(d_)) {
        switch(T(i_)) {
        case  4:
          t=dget(d_,sk(i_)); if(!t) t=null;
          r=amend_fe(k_(f),0,t,0); EC(r);
          e=dset(d_,sk(i_),r); _k(r); if(E(e)) goto cleanup;
          PROPAGATE_RESULT(k_(d_));
          break;
        case -4:
          i0=k(3,0,k_(i_)); EC(i0);
          i2=k(16,t(1,1),k_(i_));
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=dget(d_,sk(i0)); if(!t) t=null;
          _k(pf->ri); pf->ri=i0;
          if(n(i2)) {
            if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
            stack[sp]=(sf){t, i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
            continue;
          }
          else {
            _k(i2);
            r=amend_fe(k_(f),0,t,0); EC(r);
            e=dset(d_,sk(i0),r); _k(r); if(E(e)) goto cleanup;
            PROPAGATE_RESULT(k_(d_));
            break;
          }
        case  6:
          pdu=px(d_);
          pk=px(pdu[0]); pv=px(pdu[1]);
          for(u64 i=0;i<n(pdu[0]);++i) {
            r=amend_fe(k_(f),0,k_(pv[i]),0); EC(r);
            e=dset(d_,pk[i],r); _k(r); if(E(e)) goto cleanup;
          }
          PROPAGATE_RESULT(k_(d_));
          break;
        case  0:
          i0=k(3,0,k_(i_)); EC(i0);
          i2=k(16,t(1,1),k_(i_));
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=kmix(i2); if(E(t)) { _k(i0); _k(i2); e=t; goto cleanup; }
          _k(i2); i2=t;
          if(s(i0)) { _k(i0); _k(i2); e=KERR_TYPE; goto cleanup; }
          switch(T(i0)) {
          case 4:
            t=dget(d_,sk(i0)); if(!t) t=null;
            _k(pf->ri); pf->ri=i0;
            if(n(i2)) {
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp]=(sf){t, i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i2);
              r=amend_fe(k_(f),0,t,0); EC(r);
              e=dset(d_,sk(i0),r); _k(r); if(E(e)) goto cleanup;
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case -4:
            if(n(i2)) {
              char **pi0=px(i0);
              _k(pf->ri); pf->ri=i0;
              if(pf->j>=n(i0)) { _k(i2); e=KERR_INDEX; goto cleanup; }
              t=dget(d_,pi0[pf->j]); if(!t) t=null;
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp]=(sf){t, i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i2);
              char **pi0=px(i0);
              for(u64 i=0;i<n(i0);++i) {
                t=dget(d_,pi0[i]); if(!t) t=null;
                r=amend_fe(k_(f),0,t,0);
                if(E(r)){ _k(i0); e=r; goto cleanup; }
                e=dset(d_,pi0[i],r); _k(r); if(E(e)) { _k(i0); goto cleanup; }
              }
              _k(i0);
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case  6:
            pdu=px(d_);
            keys=pdu[0];
            pk=px(keys);
            if(n(i2)) {
              if(!n(keys)) { _k(i2); PROPAGATE_RESULT(k_(d_)); break; }  /* no items: nothing to amend */
              _k(pf->ri); pf->ri=k_(keys);
              if(pf->j>=n(keys)) { _k(i2); e=KERR_INDEX; goto cleanup; }
              t=dget(d_,pk[pf->j]); if(!t) t=null;
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp]=(sf){t, i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i2);
              for(u64 i=0;i<n(keys);++i) {
                t=dget(d_,pk[i]); if(!t) t=null;
                r=amend_fe(k_(f),0,t,0); EC(r);
                e=dset(d_,pk[i],r); _k(r); if(E(e)) goto cleanup;
              }
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case  0:; {
            K *pi0u=px(i0);
            K *pi2=px(i2);
            /* Single-element scatter (e.g. a deeply nested ,,,..x index path):
             * descend in place by reprocessing this frame with the sub-path
             * instead of recursing kamend3_, so deep nesting stays off the C
             * stack and isn't capped by maxr (calibrated for the eval frame,
             * not this one) -- a small-stack stack error on Cygwin/msys, t186. */
            if(n(i0)==1) {
              K q=tn(0,1+n(i2));
              K *pq=px(q);
              pq[0]=k_(pi0u[0]);
              for(u64 j=0;j<n(i2);++j) { pq[1+j]=k_(pi2[j]); }
              _k(i0); _k(i2);
              _k(pf->i); pf->i=q;
              _k(pf->r); pf->r=0;
              _k(pf->ri); pf->ri=0;
              pf->j=0;
              continue;
            }
            for(u64 i=0;i<n(i0);++i) {
              K q=tn(0,1+n(i2));
              K *pq=px(q);
              pq[0]=k_(pi0u[i]);
              for(u64 j=0;j<n(i2);++j) { pq[1+j]=k_(pi2[j]); }
              r=kamend3_(k_(d_),q,k_(f));
              if(E(r)) { _k(i0); _k(i2); e=r; goto cleanup; }
              _k(r);
            }
            _k(i0); _k(i2);
            PROPAGATE_RESULT(k_(d_));
            break; }
          default: _k(i0); _k(i2); e=KERR_TYPE; goto cleanup;
          } break;
        default: e=KERR_TYPE; goto cleanup;
        }
      }
      else if(s(d_)) {
        e=KERR_TYPE;
        goto cleanup;
      }
      else {
        pdu=px(d_);
        switch(T(i_)) {
        case  1:
          if(ik(i_)<0||(K)(ik(i_))>=n(d_)) { e=KERR_INDEX; goto cleanup; }
          t=k(13,k_(d_),k_(i_)); EC(t);
          r=amend_fe(k_(f),0,t,0); EC(r);
          _k(pdu[ik(i_)]); pdu[ik(i_)]=r;
          PROPAGATE_RESULT(k_(d_));
          break;
        case  8:
          if(jk(i_)<0||(u64)(jk(i_))>=n(d_)) { e=KERR_INDEX; goto cleanup; }
          t=k(13,k_(d_),k_(i_)); EC(t);
          r=amend_fe(k_(f),0,t,0); EC(r);
          _k(pdu[jk(i_)]); pdu[jk(i_)]=r;
          PROPAGATE_RESULT(k_(d_));
          break;
        case -1:
          i0=k(3,0,k_(i_)); EC(i0); /* *i_ */
          i2=k(16,t(1,1),k_(i_));   /* 1_i_ */
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=k(13,k_(d_),i0);  /* d_@i0 */
          if(E(t)){ _k(i2); e=t; goto cleanup; }
          _k(pf->ri); pf->ri=i0;
          if(n(i2)) {
            if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
            stack[sp]=(sf){t, i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
            continue;
          }
          else {
            _k(i2);
            r=amend_fe(k_(f),0,t,0); EC(r);
            _k(pdu[ik(i0)]); pdu[ik(i0)]=r;
            PROPAGATE_RESULT(k_(d_));
            break;
          }
        case -8:
          i0=k(3,0,k_(i_)); EC(i0); /* *i_ */
          i2=k(16,t(1,1),k_(i_));   /* 1_i_ */
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=k(13,k_(d_),k_(i0));  /* d_@i0 (keep i0 live: long atom is boxed) */
          if(E(t)){ _k(i0); _k(i2); e=t; goto cleanup; }
          _k(pf->ri); pf->ri=i0;
          if(n(i2)) {
            if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
            stack[sp]=(sf){t, i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
            continue;
          }
          else {
            _k(i2);
            r=amend_fe(k_(f),0,t,0); EC(r);
            _k(pdu[jk(i0)]); pdu[jk(i0)]=r;
            PROPAGATE_RESULT(k_(d_));
            break;
          }
        case  6:
          i(n(d_), r=amend_fe(k_(f),0,k_(pdu[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
          PROPAGATE_RESULT(k_(d_));
          break;
        case  0:
          i0=k(3,0,k_(i_)); EC(i0);
          i2=k(16,t(1,1),k_(i_));
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=kmix(i2); if(E(t)) { _k(i0); _k(i2); e=t; goto cleanup; }
          _k(i2); i2=t;
          if(s(i0)) { _k(i0); _k(i2); e=KERR_TYPE; goto cleanup; }
          switch(T(i0)) {
          case  1:
            if(ik(i0)<0||(K)(ik(i0))>=n(d_)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; }
            t=k_(pdu[ik(i0)]);
            _k(pf->ri); pf->ri=i0;
            if(n(i2)) {
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp]=(sf){t, i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i2);
              r=amend_fe(k_(f),0,t,0); EC(r);
              _k(pdu[ik(i0)]); pdu[ik(i0)]=r;
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case  8:
            if(jk(i0)<0||(u64)(jk(i0))>=n(d_)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; }
            t=k_(pdu[jk(i0)]);
            _k(pf->ri); pf->ri=i0;
            if(n(i2)) {
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp]=(sf){t, i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i2);
              r=amend_fe(k_(f),0,t,0); EC(r);
              _k(pdu[jk(i0)]); pdu[jk(i0)]=r;
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case -1:;
            /* empty path element: no-op, exactly as the 4-arg machine does --
               without this, deeper paths hit pf->j>=n(i0) on entry: 'index */
            if(!n(i0)) { _k(i0); _k(i2); PROPAGATE_RESULT(k_(d_)); break; }
            i32 *pi0=px(i0);
            /* first visit only: the bounds depend on i0/n(d_), both fixed for
               the frame's life -- re-validating per revisit made a repeated
               index quadratic (a[;860132#0j;1]:"9" ran ~25min) */
            if(!pf->j) i(n(i0),if(pi0[i]<0||(K)pi0[i]>=n(d_)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; })
            if(n(i2)) {
              if(pf->j>=n(i0)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; }
              _k(pf->ri); pf->ri=i0;
              if(sp==sm) { i64 pfx=pf-stack; stack=xrealloc(stack,sizeof(sf)*(sm*=2)); pf=&stack[pfx]; }
              stack[sp]=(sf){k_(pdu[pi0[pf->j]]), i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
              }
            else {
              _k(i0); _k(i2);
              i(n(i0),r=amend_fe(k_(f),0,k_(pdu[pi0[i]]),0); EC(r); _k(pdu[pi0[i]]); pdu[pi0[i]]=r)
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case -8: {
            if(!n(i0)) { _k(i0); _k(i2); PROPAGATE_RESULT(k_(d_)); break; } /* see case -1 */
            i64 *pj0=px(i0);
            if(!pf->j) i(n(i0),if(pj0[i]<0||(u64)pj0[i]>=n(d_)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; }) /* see case -1 */
            if(n(i2)) {
              if(pf->j>=n(i0)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; }
              _k(pf->ri); pf->ri=i0;
              if(sp==sm) { i64 pfx=pf-stack; stack=xrealloc(stack,sizeof(sf)*(sm*=2)); pf=&stack[pfx]; }
              stack[sp]=(sf){k_(pdu[pj0[pf->j]]), i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
              }
            else {
              _k(i0); _k(i2);
              i(n(i0),r=amend_fe(k_(f),0,k_(pdu[pj0[i]]),0); EC(r); _k(pdu[pj0[i]]); pdu[pj0[i]]=r)
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          }
          case  6:
            if(n(i2)) {
              if(pf->j>=n(d_)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; }
              pf->r=tn(0,n(d_));
              _k(pf->ri); pf->ri=i0;
              if(sp==sm) { i64 pfx=pf-stack; stack=xrealloc(stack,sizeof(sf)*(sm*=2)); pf=&stack[pfx]; }
              stack[sp]=(sf){k_(pdu[pf->j]), i2, 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i0); _k(i2);
              i(n(d_),r=amend_fe(k_(f),0,k_(pdu[i]),0); EC(r); _k(pdu[i]); pdu[i]=r)
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case  0:; {
            K *pi0u=px(i0);
            K *pi2=px(i2);
            /* Single-element scatter: reprocess this frame in place rather than
             * recursing -- see the matching dict-branch case above. */
            if(n(i0)==1) {
              K q=tn(0,1+n(i2));
              K *pq=px(q);
              pq[0]=k_(pi0u[0]);
              for(u64 j=0;j<n(i2);++j) { pq[1+j]=k_(pi2[j]); }
              _k(i0); _k(i2);
              _k(pf->i); pf->i=q;
              _k(pf->r); pf->r=0;
              _k(pf->ri); pf->ri=0;
              pf->j=0;
              continue;
            }
            for(u64 i=0;i<n(i0);++i) {
              K q=tn(0,1+n(i2));
              K *pq=px(q);
              pq[0]=k_(pi0u[i]);
              for(u64 j=0;j<n(i2);++j) { pq[1+j]=k_(pi2[j]); }
              r=kamend3_(k_(d_),q,k_(f));
              if(E(r)) { _k(i0); _k(i2); e=r; goto cleanup; }
              _k(r);
            }
            _k(i2);
            PROPAGATE_RESULT(k_(d_));
            _k(i0);
            break; }
          default: _k(t); _k(i0); e=KERR_TYPE; goto cleanup;
          }
          break;
        default: e=KERR_TYPE; goto cleanup;
        }
      }
      break;
    default: e=KERR_RANK; goto cleanup;
    }
freeframe:
    --sp;
    if(sp>0) _k(stack[sp].d);
    _k(stack[sp].i);
    _k(stack[sp].r);
    _k(stack[sp].ri);
  }
  _k(d); _k(i); _k(f);
  d=stack[0].d;
  xfree(stack);
  --dd;
  return knorm(d);
cleanup:
  --dd;
  if(stack) {
    while(sp--) {
      _k(stack[sp].d);
      _k(stack[sp].i);
      _k(stack[sp].r);
      _k(stack[sp].ri);
    }
    xfree(stack);
  }
  _k(d); _k(i); _k(f);
  return e;
}

K kamend3(K d, K i, K f) {
  K r,e,sym=0,own=0,t,*prk;

  if(d==inull||i==inull||f==inull) {
    K args=tn(0,3); K *pa=px(args);
    pa[0]=kcp(d); if(E(pa[0])) { e=pa[0]; _k(args); goto cleanup; }
    pa[1]=kcp(i); if(E(pa[1])) { e=pa[1]; _k(args); goto cleanup; }
    pa[2]=!f?inull:f<256?t(1,st(0xc0,f+32)):kcp(f); if(E(pa[2])) { e=pa[2]; _k(args); goto cleanup; }
    args=st(0x81,args);
    K g=t(1,st(0xc0,43)); /* . */
    _k(d); _k(i); _k(f);
    return wrap_proj(g, args);
  }

  if(!d) { e=KERR_TYPE; goto cleanup; }
  if(s(i)) { e=KERR_TYPE; goto cleanup; }
  if(!ISF(f)) { e=KERR_TYPE; goto cleanup; }
  if(4==T(d)&&!s(d)) { sym=d; d=hget(sym,&own); EC(d); }
  else if(T(d)<=0 && 1<((ko*)(b(48)&d))->r) { K d2=kcp(d); EC(d2); _k(d); d=d2; }

  // cannot amend entire ktree
  if(d==ktree && T(i)<=0 && n(i)==0) { e=KERR_RESERVED; goto cleanup; }

  if(T(i)<=0 && !n(i)) r=kamend3_(d,i,f); /* amend entire */
  else if(ISF(d) && 0xc0==s(f) && 32==ck(f)) { /* error trap */
    int e0=EFLAG; EFLAG=0;
    t=k(11,d,i); /* d . i */
    EFLAG=e0;
    r=tn(0,2); prk=px(r);
    if(t<EMAX) { prk[0]=t(1,1); prk[1]=tnv(3,strlen(E[t]),xmemdup(E[t],1+strlen(E[t]))); }
    else if(E(t)) { prk[0]=t(1,1); prk[1]=tnv(3,strlen(sk(t)),xmemdup(sk(t),1+strlen(sk(t)))); }
    else { prk[0]=t(1,0); prk[1]=t; }
    r=knorm(r);
    sym=0;  /* a trap amends nothing: @[`f;x;:] is the result of the call, and
               f is not assigned (it used to become that result) */
  }
  else if((T(d)>0&&T(d)!=6) || ISF(d)) { e=KERR_RANK; goto cleanup; }
  else r=kamend3_(d,i,f);

  if(E(r)) return r;
  else if(sym) return hput(sym,r,own);
  else return r;
cleanup:
  _k(d); _k(i); _k(f);
  return e;
}

static K kamend4_(K d, K i, K f, K y) {
  K r,e,*pdu,t,i0,i2,v,*pv,keys,ym,*pym;
  char **pk;
  typedef struct { K d,i,y,r,ri,p; u64 j; int wn,un; } sf;
  i32 sm=32,sp=0,*pi;
  sf *stack=0;
  static int dd=0;
  if(++dd>maxr || (!(dd&7)&&stack_low())) { e=KERR_STACK; goto cleanup; }

#define PROPAGATE_RESULT(x) do { \
    K pr_=(x); int un_=0; \
    if(pf->wn && dempty(pr_)) { _k(pr_); pr_=null; un_=1; } /* nothing was put in: still nul */ \
    if(sp == 1) { _k(pf->d); pf->d=pr_; break; } \
    sf *p=&stack[pf->p]; \
    _k(p->r); p->r=pr_; p->un=un_; \
  } while(0)

  if(T(i)<=0 && !n(i)) { /* amend entire */
    r=amend_fe(k_(f),d,y,0);
    _k(i); _k(f);
    --dd;
    return r;
  }
  /* if not amend entire, must be a list or dict */
  if(s(d)&&0x80!=s(d)) { e=KERR_TYPE; goto cleanup; }

  stack = xmalloc(sizeof(sf)*sm);
  stack[sp++] = (sf){k_(d), k_(i), k_(y), 0, 0, 0, 0, 0, 0};

  while(sp) {
    sf *pf = &stack[sp-1];
    if(sp>1 && !pf->r && !pf->ri && !pf->j) { /* fresh child frame */
      K g=amend_privatize(pf->d);
      if(E(g)) { e=g; goto cleanup; }
      pf->d=g;
    }
    if(6==T(pf->d)) { pf->d=dnew(); pf->wn=1; }  /* nul is the empty dict (note above hget) */
    K d_ = pf->d;
    K i_ = pf->i;
    K y_ = pf->y;
    K r_ = pf->r;
    K ri_ = pf->ri;
    if(s(i_)) { e=KERR_TYPE; goto cleanup; }

    if(r_) {
      pf->r=knorm(pf->r); r_=pf->r;
      if(!ri_) {
        PROPAGATE_RESULT(k_(r_)); goto freeframe;
      }
      if(0x80 == s(d_)) {
        if(T(ri_) == 4) {
          if(!pf->un) (void)dset(d_, sk(ri_), r_);  /* nothing was put under the key: it is not made */
          PROPAGATE_RESULT(k_(d_)); goto freeframe;
        }
        else if(T(ri_) == -4) {
          pk=px(ri_);
          if(!pf->un) (void)dset(d_, pk[pf->j], r_);
          _k(pf->r); pf->r=0;
          if(++pf->j==n(ri_)) {
            PROPAGATE_RESULT(k_(d_)); goto freeframe;
          }
        }
      }
      else {
        pdu=px(d_);
        if(T(ri_) == 1) {
          _k(pdu[ik(ri_)]); pdu[ik(ri_)]=k_(r_);
          PROPAGATE_RESULT(k_(d_)); goto freeframe;
        }
        else if(T(ri_) == -1) {
          pi=px(ri_);
          _k(pdu[pi[pf->j]]); pdu[pi[pf->j]]=k_(r_);
          _k(pf->r); pf->r=0;
          if(++pf->j==n(ri_)) {
            PROPAGATE_RESULT(k_(d_)); goto freeframe;
          }
        }
        else if(T(ri_) == 8) {
          _k(pdu[jk(ri_)]); pdu[jk(ri_)]=k_(r_);
          PROPAGATE_RESULT(k_(d_)); goto freeframe;
        }
        else if(T(ri_) == -8) {
          i64 *pij=px(ri_);
          _k(pdu[pij[pf->j]]); pdu[pij[pf->j]]=k_(r_);
          _k(pf->r); pf->r=0;
          if(++pf->j==n(ri_)) {
            PROPAGATE_RESULT(k_(d_)); goto freeframe;
          }
        }
        else if(T(ri_) == 6) {
          _k(pdu[pf->j]); pdu[pf->j]=k_(r_);
          _k(pf->r); pf->r=0;
          /* a nul iterates the FRAME's list d_, not the outermost target d --
             comparing against n(d) only worked when the two lengths happened
             to coincide (e.g. every dict payload was 3 slots).  With unequal
             lengths it either stopped early (silently leaving the tail
             unamended) or overran into a spurious index error. */
          if(++pf->j==n(d_)) {
            PROPAGATE_RESULT(k_(d_)); goto freeframe;
          }
        }
      }
    }

    switch(T(d_)) {
    case -1: case -2: case -8: case -9: case -3: case -4:
      if(i_==inull)i_=null;
      switch(T(i_)) {
      case  1:
        r=kamendi4v(k_(d_),k_(i_),k_(f),k_(y_)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case  8: /* long index into big typed vector */
        r=kamendi4v(k_(d_),k_(i_),k_(f),k_(y_)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case -1:
        if(n(i_)!=1) { e=KERR_RANK; goto cleanup; }
        i0=k(3,0,k_(i_)); EC(i0);
        r=kamendi4v(k_(d_),i0,k_(f),k_(y_)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case -8: /* 1-elt long path level into big typed vector */
        if(n(i_)!=1) { e=KERR_RANK; goto cleanup; }
        i0=k(3,0,k_(i_)); EC(i0);
        r=kamendi4v(k_(d_),i0,k_(f),k_(y_)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case  6:
        r=kamendi4v(k_(d_),k_(i_),k_(f),k_(y_)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      case  0:
        if(n(i_)!=1) { e=KERR_RANK; goto cleanup; }
        i0=k(3,0,k_(i_)); EC(i0);
        if(i0==inull)i0=null;
        r=kamendi4v(k_(d_),i0,k_(f),k_(y_)); EC(r);
        PROPAGATE_RESULT(r);
        break;
      default: e=KERR_TYPE; goto cleanup;
      } break;
    case 0:
      if(0x80 == s(d_)) {
        if(i_==inull)i_=null;
        switch(T(i_)) {
        case  4:
          t=dget(d_,sk(i_)); if(!t) t=null;
          r=amend_fe(k_(f),t,k_(y_),0); EC(r);
          e=dset(d_,sk(i_),r); _k(r); if(E(e)) goto cleanup;
          PROPAGATE_RESULT(k_(d_));
          break;
        case -4:
          i0=k(3,0,k_(i_)); EC(i0);
          i2=k(16,t(1,1),k_(i_));
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=dget(d_,sk(i0)); if(!t) t=null;
          _k(pf->ri); pf->ri=i0;
          if(n(i2)) {
            if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
            stack[sp]=(sf){t, i2, k_(y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
            continue;
          }
          else {
            _k(i2);
            r=amend_fe(k_(f),t,k_(y_),0); EC(r);
            e=dset(d_,sk(i0),r); _k(r); if(E(e)) goto cleanup;
            PROPAGATE_RESULT(k_(d_));
            break;
          }
        case  6:
          pdu=px(d_);
          pk=px(pdu[0]);
          v=pdu[1]; pv=px(v);
          if(T(y_)<=0&&!s(y_)&&n(v)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          if(T(y_)<=0&&!s(y_)) {
            ym=kmix(y_); EC(ym);
            pym=px(ym);
            for(u64 i=0;i<n(v);++i) {
              r=amend_fe(k_(f),k_(pv[i]),k_(pym[i]),0); if(E(r)) { _k(ym); e=r; goto cleanup; };
              e=dset(d_,pk[i],r); _k(r); if(E(e)) goto cleanup;
            }
            _k(ym);
          }
          else {
            for(u64 i=0;i<n(v);++i) {
              r=amend_fe(k_(f),k_(pv[i]),k_(y_),0); EC(r);
              e=dset(d_,pk[i],r); _k(r); if(E(e)) goto cleanup;
            }
          }
          PROPAGATE_RESULT(k_(d_));
          break;
        case  0:
          if(n(i_)==1) { /* special case of one item list i */
            i0=k(3,0,k_(i_)); EC(i0);
            r=kamendi4d(k_(d_),i0,k_(f),k_(y_)); EC(r);
            PROPAGATE_RESULT(r);
            break;
          }
          i0=k(3,0,k_(i_)); EC(i0);
          i2=k(16,t(1,1),k_(i_));
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=kmix(i2); if(E(t)) { _k(i0); _k(i2); e=t; goto cleanup; }
          _k(i2); i2=t;
          if(i0==inull)i0=null;
          if(s(i0)) { _k(i0); _k(i2); e=KERR_TYPE; goto cleanup; }
          switch(T(i0)) {
          case 4:
            t=dget(d_,sk(i0)); if(!t) t=null;
            _k(pf->ri); pf->ri=i0;
            if(n(i2)) {
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              /* k_(y_), NOT k_(y): once an ancestor level has scattered, y_
                 is this frame's SLICE of y -- pushing the outermost y put
                 the whole vector back at every leaf below a symbol level
                 (.[d;(`a`b;`x;`p);:;10 20] set both leaves to 10 20) */
              stack[sp]=(sf){t, i2, k_(y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i2);
              r=amend_fe(k_(f),t,k_(y_),0); EC(r);
              e=dset(d_,sk(i0),r); _k(r); if(E(e)) goto cleanup;
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case -4:
            if(T(y_)<=0&&!s(y_)) {
              if(n(y_)!=n(i0)) { _k(i0); _k(i2); e=KERR_LENGTH; goto cleanup; }
              ym=kmix(y_); if(E(ym)) { _k(i0); _k(i2); e=ym; goto cleanup; }
              pym=px(ym);
            }
            else ym=0;
            if(n(i2)) {
              char **pi0=px(i0);
              _k(pf->ri); pf->ri=i0;
              if(pf->j>=n(i0)) { _k(i2); _k(ym); e=KERR_INDEX; goto cleanup; }
              t=dget(d_,pi0[pf->j]); if(!t) t=null;
              if(sp==sm) { i64 pfx=pf-stack; stack=xrealloc(stack,sizeof(sf)*(sm*=2)); pf=&stack[pfx]; }
              stack[sp]=(sf){t, i2, k_(ym?pym[pf->j]:y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
              _k(ym);
              continue;
            }
            else {
              _k(i2);
              char **pi0=px(i0);
              for(u64 i=0;i<n(i0);++i) {
                t=dget(d_,pi0[i]); if(!t) t=null;
                r=amend_fe(k_(f),t,k_(ym?pym[i]:y_),0);
                if(E(r)) { _k(i0); _k(ym); e=r; goto cleanup; }
                e=dset(d_,pi0[i],r); _k(r); if(E(e)) { _k(i0); _k(ym); goto cleanup; }
              }
              _k(i0); _k(ym);
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case  6:
            pdu=px(d_);
            keys=pdu[0];
            pk=px(keys);
            if(T(y_)<=0&&!s(y_)) {
              if(n(y_)!=n(keys)) { _k(i2); e=KERR_LENGTH; goto cleanup; }
              ym=kmix(y_); if(E(ym)) { _k(i2); e=ym; goto cleanup; }
              pym=px(ym);
            }
            else ym=0;
            if(n(i2)) {
              if(!n(keys)) { _k(i2); _k(ym); PROPAGATE_RESULT(k_(d_)); break; }  /* no items: nothing to amend */
              _k(pf->ri); pf->ri=k_(keys);
              if(pf->j>=n(keys)) { _k(i2); _k(ym); e=KERR_INDEX; goto cleanup; }
              t=dget(d_,pk[pf->j]); if(!t) t=null;
              if(sp==sm) { i64 pfx=pf-stack; stack=xrealloc(stack,sizeof(sf)*(sm*=2)); pf=&stack[pfx]; }
              stack[sp]=(sf){t, i2, k_(ym?pym[pf->j]:y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
              _k(ym);
              continue;
            }
            else {
              _k(i2);
              for(u64 i=0;i<n(keys);++i) {
                t=dget(d_,pk[i]); if(!t) t=null;
                r=amend_fe(k_(f),t,k_(ym?pym[i]:y_),0);
                if(E(r)) { _k(ym); e=r; goto cleanup; }
                e=dset(d_,pk[i],r); _k(r); if(E(e)) { _k(ym); goto cleanup; }
              }
              PROPAGATE_RESULT(k_(d_));
              _k(ym);
              break;
            }
          case  0:
            if(T(y_)<=0&&!s(y_)) {
              if(n(y_)!=n(i0)) { _k(i0); _k(i2); e=KERR_LENGTH; goto cleanup; }
              ym=kmix(y_); if(E(ym)) { _k(i0); _k(i2); e=ym; goto cleanup; }
              pym=px(ym);
            }
            else ym=0;
            K *pi0=px(i0);
            for(u64 i=0;i<n(i0);++i) {
              K q=tn(0,1+n(i2));
              K *pq=px(q);
              pq[0]=k_(pi0[i]);
              K *pi2=px(i2);
              for(u64 j=0;j<n(i2);++j) { pq[1+j]=k_(pi2[j]); }
              r=kamend4_(k_(d_),q,k_(f),k_(ym?pym[i]:y_));
              if(E(r)) { _k(i0); _k(i2); _k(ym); e=r; goto cleanup; }
              _k(r);
            }
            _k(i2);
            PROPAGATE_RESULT(k_(d_));
            _k(i0); _k(ym);
            break;
          default: _k(i0); _k(i2); e=KERR_TYPE; goto cleanup;
          } break;
        default: e=KERR_TYPE; goto cleanup;
        }
      }
      else if(s(d_)) {
        e=KERR_TYPE;
        goto cleanup;
      }
      else {
        pdu=px(d_);
        if(i_==inull)i_=null;
        switch(T(i_)) {
        case  1:
          if(ik(i_)<0||(K)(ik(i_))>=n(d_)) { e=KERR_INDEX; goto cleanup; }
          t=k(13,k_(d_),k_(i_)); EC(t);
          r=amend_fe(k_(f),t,k_(y_),0); EC(r);
          _k(pdu[ik(i_)]); pdu[ik(i_)]=r;
          PROPAGATE_RESULT(k_(d_));
          break;
        case  8:
          if(jk(i_)<0||(u64)(jk(i_))>=n(d_)) { e=KERR_INDEX; goto cleanup; }
          t=k(13,k_(d_),k_(i_)); EC(t);
          r=amend_fe(k_(f),t,k_(y_),0); EC(r);
          _k(pdu[jk(i_)]); pdu[jk(i_)]=r;
          PROPAGATE_RESULT(k_(d_));
          break;
        case -1:
          i0=k(3,0,k_(i_)); EC(i0); /* *i_ */
          i2=k(16,t(1,1),k_(i_));   /* 1_i_ */
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=k(13,k_(d_),i0);  /* d_@i0 */
          if(E(t)){ _k(i2); e=t; goto cleanup; }
          _k(pf->ri); pf->ri=i0;
          if(n(i2)) {
            if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
            stack[sp]=(sf){t, i2, k_(y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
            continue;
          }
          else {
            _k(i2);
            r=amend_fe(k_(f),t,k_(y_),0); EC(r);
            _k(pdu[ik(i0)]); pdu[ik(i0)]=r;
            PROPAGATE_RESULT(k_(d_));
            break;
          }
        case -8:
          i0=k(3,0,k_(i_)); EC(i0); /* *i_ */
          i2=k(16,t(1,1),k_(i_));   /* 1_i_ */
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=k(13,k_(d_),k_(i0));  /* d_@i0 (keep i0 live: long atom is boxed) */
          if(E(t)){ _k(i0); _k(i2); e=t; goto cleanup; }
          _k(pf->ri); pf->ri=i0;
          if(n(i2)) {
            if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
            stack[sp]=(sf){t, i2, k_(y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
            continue;
          }
          else {
            _k(i2);
            r=amend_fe(k_(f),t,k_(y_),0); EC(r);
            _k(pdu[jk(i0)]); pdu[jk(i0)]=r;
            PROPAGATE_RESULT(k_(d_));
            break;
          }
        case  6:
          if(T(y_)<=0&&!s(y_)&&n(d_)!=n(y_)) { e=KERR_LENGTH; goto cleanup; }
          if(T(y_)<=0&&!s(y_)) {
            ym=kmix(y_); EC(ym);
            pym=px(ym);
            /* n(d_), NOT n(d): pdu points at the FRAME's list.  Benign only
               while nul frames are always top frames (d_==d); the kamend3_
               twin already used n(d_).  Same class as the n(d)/n(d_) fix in
               the resume steps above. */
            i(n(d_), r=amend_fe(k_(f),k_(pdu[i]),k_(pym[i]),0); if(E(r)) { _k(ym); e=r; goto cleanup; }; _k(pdu[i]); pdu[i]=r)
            _k(ym);
          }
          else i(n(d_), r=amend_fe(k_(f),k_(pdu[i]),k_(y_),0); EC(r); _k(pdu[i]); pdu[i]=r)
          PROPAGATE_RESULT(k_(d_));
          break;
        case  0:
          if(n(i_)==1) { /* special case of one item list i */
            i0=k(3,0,k_(i_)); EC(i0);
            r=kamendi4v(k_(d_),i0,k_(f),k_(y_)); EC(r);
            PROPAGATE_RESULT(r);
            break;
          }
          i0=k(3,0,k_(i_)); EC(i0);
          i2=k(16,t(1,1),k_(i_));
          if(E(i2)) { _k(i0); e=i2; goto cleanup; }
          t=kmix(i2); if(E(t)) { _k(i0); _k(i2); e=t; goto cleanup; }
          _k(i2); i2=t;
          if(i0==inull)i0=null;
          if(s(i0)) { _k(i0); _k(i2); e=KERR_TYPE; goto cleanup; }
          switch(T(i0)) {
          case  1:
            if(ik(i0)<0||(K)(ik(i0))>=n(d_)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; }
            t=k_(pdu[ik(i0)]);
            _k(pf->ri); pf->ri=i0;
            if(n(i2)) {
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp]=(sf){t, i2, k_(y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i2);
              r=amend_fe(k_(f),t,k_(y_),0); EC(r);
              _k(pdu[ik(i0)]); pdu[ik(i0)]=r;
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case  8:
            if(jk(i0)<0||(u64)(jk(i0))>=n(d_)) { _k(i0); _k(i2); e=KERR_INDEX; goto cleanup; }
            t=k_(pdu[jk(i0)]);
            _k(pf->ri); pf->ri=i0;
            if(n(i2)) {
              if(sp==sm) stack=xrealloc(stack,sizeof(sf)*(sm*=2));
              stack[sp]=(sf){t, i2, k_(y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
              continue;
            }
            else {
              _k(i2);
              r=amend_fe(k_(f),t,k_(y_),0); EC(r);
              _k(pdu[jk(i0)]); pdu[jk(i0)]=r;
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case -1:
            if(!n(i0)) { _k(i0); _k(i2); PROPAGATE_RESULT(k_(d_)); break; }
            if(T(y_)<=0&&!s(y_)) {
              if(n(y_)!=n(i0)) { _k(i0); _k(i2); e=KERR_LENGTH; goto cleanup; }
              ym=kmix(y_); if(E(ym)) { _k(i0); _k(i2); e=ym; goto cleanup; }
              pym=px(ym);
            }
            else ym=0;
            i32 *pi0=px(i0);
            /* first visit only -- see kamend3_ case -1 */
            if(!pf->j) i(n(i0),if(pi0[i]<0||(K)pi0[i]>=n(d_)) { _k(i0); _k(i2); _k(ym); e=KERR_INDEX; goto cleanup; })
            if(n(i2)) {
              if(pf->j>=n(i0)) { _k(i0); _k(i2); _k(ym); e=KERR_INDEX; goto cleanup; }
              _k(pf->ri); pf->ri=i0;
              if(sp==sm) { i64 pfx=pf-stack; stack=xrealloc(stack,sizeof(sf)*(sm*=2)); pf=&stack[pfx]; }
              stack[sp]=(sf){k_(pdu[pi0[pf->j]]), i2, k_(ym?pym[pf->j]:y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
              _k(ym);
              continue;
            }
            else {
              _k(i2);
              i(n(i0),r=amend_fe(k_(f),k_(pdu[pi0[i]]),k_(ym?pym[i]:y_),0); EC(r); _k(pdu[pi0[i]]); pdu[pi0[i]]=r)
              _k(i0); _k(ym);
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case -8: {
            if(!n(i0)) { _k(i0); _k(i2); PROPAGATE_RESULT(k_(d_)); break; }
            if(T(y_)<=0&&!s(y_)) {
              if(n(y_)!=n(i0)) { _k(i0); _k(i2); e=KERR_LENGTH; goto cleanup; }
              ym=kmix(y_); if(E(ym)) { _k(i0); _k(i2); e=ym; goto cleanup; }
              pym=px(ym);
            }
            else ym=0;
            i64 *pj0=px(i0);
            if(!pf->j) i(n(i0),if(pj0[i]<0||(u64)pj0[i]>=n(d_)) { _k(i0); _k(i2); _k(ym); e=KERR_INDEX; goto cleanup; }) /* see case -1 */
            if(n(i2)) {
              if(pf->j>=n(i0)) { _k(i0); _k(i2); _k(ym); e=KERR_INDEX; goto cleanup; }
              _k(pf->ri); pf->ri=i0;
              if(sp==sm) { i64 pfx=pf-stack; stack=xrealloc(stack,sizeof(sf)*(sm*=2)); pf=&stack[pfx]; }
              stack[sp]=(sf){k_(pdu[pj0[pf->j]]), i2, k_(ym?pym[pf->j]:y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
              _k(ym);
              continue;
            }
            else {
              _k(i2);
              i(n(i0),r=amend_fe(k_(f),k_(pdu[pj0[i]]),k_(ym?pym[i]:y_),0); EC(r); _k(pdu[pj0[i]]); pdu[pj0[i]]=r)
              _k(i0); _k(ym);
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          }
          case  6:
            pdu=px(d_);
            if(T(y_)<=0&&!s(y_)) {
              if(n(y_)!=n(d_)) { _k(i0); _k(i2); e=KERR_LENGTH; goto cleanup; }
              ym=kmix(y_); if(E(ym)) { _k(i0); _k(i2); e=ym; goto cleanup; }
              pym=px(ym);
            }
            else ym=0;
            if(n(i2)) {
              if(pf->j>=n(d_)) { _k(i0); _k(i2); _k(ym); e=KERR_INDEX; goto cleanup; }
              _k(pf->ri); pf->ri=i0;
              if(sp==sm) { i64 pfx=pf-stack; stack=xrealloc(stack,sizeof(sf)*(sm*=2)); pf=&stack[pfx]; }
              stack[sp]=(sf){k_(pdu[pf->j]), i2, k_(ym?pym[pf->j]:y_), 0, 0, sp-1, 0, 0, 0}; ++sp;
              _k(ym);
              continue;
            }
            else {
              _k(i2);
              i(n(d_),r=amend_fe(k_(f),k_(pdu[i]),k_(ym?pym[i]:y_),0); EC(r); _k(pdu[i]); pdu[i]=r)
              _k(i0); _k(ym);
              PROPAGATE_RESULT(k_(d_));
              break;
            }
          case  0:
            if(T(y_)<=0&&!s(y_)) {
              if(n(y_)!=n(i0)) { _k(i0); _k(i2); e=KERR_LENGTH; goto cleanup; }
              ym=kmix(y_); if(E(ym)) { _k(i0); _k(i2); e=ym; goto cleanup; }
              pym=px(ym);
            }
            else ym=0;
            K *pi0u=px(i0);
            K *pi2=px(i2);
            for(u64 i=0;i<n(i0);++i) {
              K q=tn(0,1+n(i2));
              K *pq=px(q);
              pq[0]=k_(pi0u[i]);
              for(u64 j=0;j<n(i2);++j) { pq[1+j]=k_(pi2[j]); }
              r=kamend4_(k_(d_),q,k_(f),k_(ym?pym[i]:y_));
              if(E(r)) { _k(i0); _k(i2); _k(ym); e=r; goto cleanup; }
              _k(r);
            }
            _k(i0); _k(i2); _k(ym);
            PROPAGATE_RESULT(k_(d_));
            break;
          default: _k(t); _k(i0); e=KERR_TYPE; goto cleanup;
          }
          break;
        default: e=KERR_TYPE; goto cleanup;
        }
      }
      break;
    default: e=KERR_RANK; goto cleanup;
    }
freeframe:
    --sp;
    if(sp>0) _k(stack[sp].d);
    _k(stack[sp].i);
    _k(stack[sp].y);
    _k(stack[sp].r);
    _k(stack[sp].ri);
  }
  _k(d); _k(i); _k(f); _k(y);
  d=stack[0].d;
  xfree(stack);
  --dd;
  return knorm(d);
cleanup:
  --dd;
  if(stack) {
    while(sp--) {
      _k(stack[sp].d);
      _k(stack[sp].i);
      _k(stack[sp].y);
      _k(stack[sp].r);
      _k(stack[sp].ri);
    }
    xfree(stack);
  }
  _k(d); _k(i); _k(f); _k(y);
  return e;
}

K kamend4(K d, K i, K f, K y) {
  K r,e,sym=0,own=0;

  if(d==inull||i==inull||f==inull||y==inull) {
    K args=tn(0,4); K *pa=px(args);
    pa[0]=kcp(d); if(E(pa[0])) { e=pa[0]; _k(args); goto cleanup; }
    pa[1]=kcp(i); if(E(pa[1])) { e=pa[1]; _k(args); goto cleanup; }
    pa[2]=!f?inull:f<256?t(1,st(0xc0,f+32)):kcp(f); if(E(pa[2])) { e=pa[2]; _k(args); goto cleanup; }
    pa[3]=kcp(y); if(E(pa[3])) { e=pa[3]; _k(args); goto cleanup; }
    args=st(0x81,args);
    K g=t(1,st(0xc0,43)); /* . */
    _k(d); _k(i); _k(f); _k(y);
    return wrap_proj(g, args);
  }

  if(!d) { e=KERR_TYPE; goto cleanup; }
  if(s(i)) { e=KERR_TYPE; goto cleanup; }
  if(!ISF(f)) { e=KERR_TYPE; goto cleanup; }
  if(4==T(d)&&!s(d)) { sym=d; d=hget(sym,&own); }
  /* value path: copy only when shared, like kamend3.  Shared interior
     children are privatized per level by amend_privatize in the descent,
     so the spine refcount alone decides here. */
  else if(T(d)<=0 && 1<((ko*)(b(48)&d))->r) { K d2=kcp(d); _k(d); d=d2; }
  EC(d);

  // cannot amend entire ktree
  if(d==ktree && T(i)<=0 && n(i)==0) { e=KERR_RESERVED; goto cleanup; }

  r=kamend4_(d,i,f,y);

  if(E(r)) return r;
  else if(sym) return hput(sym,r,own);
  else return r;
cleanup:
  _k(d); _k(i); _k(f); _k(y);
  return e;
}

K kslide(K f, K a, K x, char *av) {
  K r=0,*prk,xm=0,*pxm,e;
  u32 n;
  u64 s,v=2,m;  /* nx and an i64 stride may both exceed 2^32 */
  i64 stride;
  K ff=f;
  i8 Tx;

  if(T(f)==10||T(a)==10||T(x)==10) {
    K args=tn(0,3); K *pa=px(args);
    pa[0]=a; pa[1]=f; pa[2]=x;
    args=st(0x81,args);
    K g=t(1,st(0xc0,48)); /* _ */
    return wrap_proj(g, args);
  }

  Tx=tx; if(s(x)) { if(!VST(x)) { e=KERR_TYPE; goto cleanup; } Tx=15; }
  if(!intatom(a)) { e=KERR_TYPE; goto cleanup; }
  stride=ta==8?jk(a):ik(a);
  if((ta==1 && (stride==INT32_MAX || stride==INT32_MIN || stride==INT32_MIN+1))
     || (ta==8 && (stride==J_INF || stride==J_NULL || stride==J_NINF))) {
    e=KERR_DOMAIN; goto cleanup;
  }
  if(!stride) { e=KERR_TYPE; goto cleanup; }
  if(Tx<=0&&!nx) { _k(f); _k(a); _k(x); return tn(0,0); }
  if(ta<=0&&!na) { _k(f); _k(a); _k(x); return tn(0,0); }
  if(Tx<0) { xm=kmix(x); EC(xm); }
  else xm=x;

  if(0xc0==s(f)) ff=ck(f)%32;

  n=av?strlen(av):0;
  if(Tx>0) {
    if(n) r=avdo(ff,k_(x),k_(x),av);
    else r=fe(k_(ff),k_(x),k_(x),av);
  }
  else {
    s=(u64)(stride<0?-stride:stride);
    /* fewer elements than one pair -> ZERO windows -> () for every stride.
       t483's golden pins this for stride 1 (ssr depends on it via ep); the
       old u32 arithmetic only reached it by accident -- m wrapped through
       (m-1)*s+v and stride 1 happened to pass the tiling check while
       stride 2 spuriously valence-errored on the same input. */
    if(nx<v) { if(xm!=x) _k(xm); _k(f); _k(a); _k(x); return tn(0,0); }
    m=(nx-v+s)/s;
    /* ragged tail is a LENGTH error, not valence (ref.md slide spec: length
       when the stride leaves a partial pair, valence when f is not dyadic) */
    if((m-1)*s+v!=n(xm)) { e=KERR_LENGTH; goto cleanup; }
    /* N.B. the adverb path below writes nx results (seed + nx-1 pairs), not
       m -- size for whichever branch runs (the av path is unreachable from
       fe today, but wiring it up must not become a heap overflow) */
    PRK(n?nx:m);
    pxm=px(xm);
    if(n) {
      prk[0]=avdo(ff,k_(pxm[0]),k_(a),av); EC(prk[0]);
      i(nx-1, prk[i+1]=avdo(ff,k_(pxm[i+1]),k_(pxm[i]),av); EC(prk[i+1]))
    }
    else if(stride<0) i(m, prk[i]=fe(k_(ff),k_(pxm[i*s+1]),k_(pxm[i*s]),av); EC(prk[i]))
    else if(stride>0) i(m, prk[i]=fe(k_(ff),k_(pxm[i*s]),k_(pxm[i*s+1]),av); EC(prk[i]))
  }

  if(xm!=x) _k(xm);
  _k(f); _k(a); _k(x);
  return knorm(r);
cleanup:
  if(xm!=x) _k(xm);
  _k(f); _k(r); _k(a); _k(x);
  return e;
}

void kdump(i32 l) {
  i32 t,m=4,n,refcount;
  u64 c,nn;  /* u64: an i32 snapshot of n(v) permanently CORRUPTED the count
                of a >2^31-element vector when \V clamped it for display */
  u32 i;
  K v;
  //if(T(gs)) return;
  //if(n(gs)!=6) return;
  K *pgs=px(gs);
  K d=pgs[1];
  if(0x80!=s(d)) return;
  if(n(d)!=3&&n(d)!=4) return;
  K keys=((K*)px(d))[0];
  K vals=((K*)px(d))[1];
  if(s(keys)||T(keys)!=-4) return;
  if(s(vals)||T(vals)!=0) return;
  if(n(keys)!=n(vals)) return;
  char **pkeys=px(keys);
  K *pvals=px(vals);
  char *p;
  if(l) {
    i(n(keys),n=strlen(pkeys[i]);if(m<n)m=n);
    for(i=0;i<n(keys);i++) {
      enum { kdump_show=30 };
      char buf[kdump_show+10]; /* prefix + "..." + NUL */
      c=nn=0; refcount=0;
      v=pvals[i];
      if(!v) continue; /* defensive: kdump walks raw dict values; never deref a NULL slot (the producers are fixed, so this should not fire) */
      t=T(v);
      if(ISF(v)) t=7;
      if(s(v)==0x80) t=5;
      mreset();
      if(T(v)<=0&&!s(v)&&n(v)>100) { c=n(v); n(v)=100; }
      const char *s0=kprint_(v,"","","");
      if(T(v)<=0&&!s(v)&&c) n(v)=c;
      snprintf(buf,sizeof(buf),"%s",s0);
      if(strlen(buf)>kdump_show) { buf[kdump_show]=0; snprintf(buf+kdump_show,sizeof(buf)-kdump_show,"..."); }
      if(t==5||t==0) i(strlen(buf),if(buf[i]=='\n')buf[i]=';');
      if((p=strchr(buf,'\n'))) { *p=0; snprintf(buf+strlen(buf),sizeof(buf)-strlen(buf),"..."); }
      if(t<=0&&!s(v)) nn=n(v);
      if(t<=0||t==2) refcount=((ko*)(b(48)&v))->r;
      if(t==6) printf("%-*s t:[%2d] c:[%10lld] r:[%2d]\n",m,pkeys[i],t,(long long)nn,refcount);
      else printf("%-*s t:[%2d] c:[%10lld] r:[%2d] %s\n",m,pkeys[i],t,(long long)nn,refcount,buf);
    }
  }
  else {
    if(n(keys)) printf("%s",pkeys[0]);
    for(i=1;i<n(keys);i++) printf(" %s",pkeys[i]);
    printf("\n");
  }
}

u64 khashcb(K x) {
  u64 r=2654435761;
  K *pxk;
  switch(s(x)) {
  case 0x80: { /* keys and values only: the capacity (slot 2) and hash-index
                  cache (slot 3) are implementation state -- dcmp-equal dicts
                  must hash equal */
    K *pd=px(x);
    r=r+khash(pd[0]); r^=r+khash(pd[1]);
    break; }
  case 0x81: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0x82: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0x83: break; /* stmt-end marker (t6-tagged); shouldn't escape the
                       parser, but the default below is exit(1) -- never
                       leave a landmine reachable by one dispatch slip */
  case 0x85: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xc0: r=r+(u64)ck(x)*2654435761U; break;
  case 0xc3: PXK; r=r+khash(pxk[0]); break;
  case 0xc5: PXK; i(nx,r^=r+khash(pxk[i])) break;
  case 0xc6: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xc7: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xc9: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xca: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xcb: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xcc: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xcd: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xce: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xcf: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xdc: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xd0: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xd1: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xd2: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xd3: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xd7: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xd8: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xd9: r=r+khash(x&(K)0xff00ffffffffffff); break;
  case 0xda: PXK; r=r+khash(pxk[0]); r^=r+khash(pxk[1]); break;
  default:
    fprintf(stderr,"error: unsupported type in khashcb()\n");
    exit(1);
  }
  return r;
}

int stack_lowcb(void) { return stack_low(); }

i32 kcmprcb(K a,K x) {
  i32 r=0,at=ta,xt=tx;
  static int d=0;
  if(++d>maxr || (!(d&7)&&stack_low())) { --d; return KERR_STACK; }
  if(ISF(a)) at=7;
  else if(s(a)==0x80) at=5;
  if(ISF(x)) xt=7;
  else if(s(x)==0x80) xt=5;

  if(at<xt) r=-1;
  else if(at>xt) r=1;
  else if(at==5) r=dcmp(a,x);
  else {
    K p=fivecolon(0,a);
    K q=fivecolon(0,x);
    r=kcmpr(p,q);
    _k(p); _k(q);
  }
  --d;
  return r;
}

K kcpcb(K x) {
  K r=KERR_TYPE,p;
  static int d=0;
  if(++d>maxr || (!(d&7)&&stack_low())) { --d; return KERR_STACK; }
  switch(s(x)) {
  case 0x80: r=dcp(x); break;
  case 0x81: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0x81); break;
  case 0x82: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0x82); break;
  case 0x83: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0x83); break;
  case 0x85: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0x85); break;
  case 0xc0: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xc0); break;
  case 0xc3: r=fncp(x); break;
  case 0xc5: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xc5); break;
  case 0xc6: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xc6); break;
  case 0xc7: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xc7); break;
  case 0xc9: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xc9); break;
  case 0xca: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xca); break;
  case 0xcb: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xcb); break;
  case 0xcc: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xcc); break;
  case 0xcd: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xcd); break;
  case 0xce: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xce); break;
  case 0xcf: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xcf); break;
  case 0xdc: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xdc); break;
  case 0xd0: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xd0); break;
  case 0xd1: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xd1); break;
  case 0xd2: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xd2); break;
  case 0xd3: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xd3); break;
  case 0xd7: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xd7); break;
  case 0xd8: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xd8); break;
  case 0xd9: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xd9); break;
  case 0xda: p=kcp(x&(K)0xff00ffffffffffff); if(E(p)) r=p; else r=set_sx(p,0xda); break;
  }
  --d;
  return r;
}

void kdp(K x) {
  kprint(k_(x),"","\n","");
}
