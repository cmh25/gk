#include "p.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "k.h"
#include "scope.h"
#include "lex.h"
#include "timer.h"
#include "repl.h"
#include "fn.h"
#include "b.h"
#include "av.h"
#include "fe.h"
#include "ipc.h"
#include "k.core/fuse.h"

/*
s > e se | se
e > o ez
se > ';' | '\n'
o > N | V | klist
ez > | e | plist
klist > '(' elist ')'
plist > '[' elist ']' pz
pz > | e | plist
elist > ee elistz
elistz > | se ee elistz
ee > | e
*/

static char *P=":+-*%&|<>=~.!@?#_^,$'/\\";

/* Set by a statement loop (pgreduce, fn.c body driver, b.c do/while/if)
   right before a pgreduce_ call whose result it will free unread.
   Consumed (cleared) at pgreduce_ entry, so nested evaluations inside the
   statement never inherit it.  A final-token indexed assignment uses it to
   skip materializing the post-write selection nobody will read. */
int pgdiscard=0;
static int inkl,inpl;

int RETURN;
int quiet;
volatile sig_atomic_t STOP;
int EFLAG=1,SIGNAL;
K EXIT;
#ifdef FUZZING
long gk_budget=GK_BUDGET;
long gk_alloc_budget=GK_ALLOC_BUDGET;
long gk_alloc_cap=GK_ALLOC_BUDGET;
long gk_work=GK_WORK_BUDGET;
#endif
int opencode=1;
char *pfile="";
int gline,glinei,gline0,gline0i,fileline,filevirtual;

/* A projection of a LAMBDA is a noun, exactly like the lambda itself: a verb
   juxtaposed on its left applies (`,{x+y}[1]` enlists, as `,{x+y}` does), it
   does not form a train.  Primitive/builtin-headed projections (0xd0/0xd9),
   compositions (0xc5), and adverb-derived functions (0xda) compose.
   fn_inner reaches the head through the wrapper chain. */
static int lambda_noun(K b) { return 0xd9==s(b) && 0xc3==s(fn_inner(b)); }

/* Values which retain verb semantics when preceded by another verb.  Keep
   this in one place: the distinction is user-visible, while the individual
   heap subtypes are not.  In particular 0xda is an adverb-derived function
   value (e.g. +/) and must compose just like a projection or train. */
static int composition_value(K x) {
  return 0xd0==s(x) || 0xc5==s(x) || 0xda==s(x)
      || (0xd9==s(x) && !lambda_noun(x));
}
char *glinep,*gline0p;

#define PARAMSMAX EVALDEPTH
K params[PARAMSMAX];
int paramsi;
void pinit(void) { i(PARAMSMAX,params[i]=st(0x81,tn(0,32))) }
/* glinep/gline0p cache the offending source line for the repl to print; a
 * trapped error never prints, so the last one is still live at exit. */
void pexit(void) { i(PARAMSMAX,n(params[i])=0;_k(params[i]))
  if(glinep) { xfree(glinep); glinep=0; }
  if(gline0p) { xfree(gline0p); gline0p=0; } }

#define GROW() do { \
  s->Sm<<=1; \
  s->S=xrealloc(s->S,s->Sm*sizeof(int)); \
  s->Rm<<=1; \
  s->R=xrealloc(s->R,s->Rm*sizeof(int)); \
  s->Vm<<=1; \
  s->V=xrealloc(s->V,s->Vm*sizeof(pn*)); } while(0);

#define LI 12
#define LJ 21
static int LL[12][21]={
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,0,0,0,0,0,-1,-1,-1,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,2,2,1,1,1,-1,-1,-1,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,3,3,3,-1,-1,-1,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,4,5,-1,-1,-1,-1,-1,-1,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,6,7,8,-1,-1,-1,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,9,9,10,10,10,9,11,9,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,12,-1,-1,-1,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,13,-1,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,14,14,15,15,15,14,16,14,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,17,17,17,17,17,17,-1,17,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,19,19,-1,-1,-1,18,-1,18,-1},
{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,20,20,21,21,21,20,-1,20,-1}
};

static int RT[22][4]={
{T001},
{T002,T003},
{T003},
{T004,T005},
{T012},
{T013},
{T014},
{T015},
{T006},
{-1},
{T002},
{T007},
{T016,T009,T017},
{T018,T009,T019,T008},
{-1},
{T002},
{T007},
{T011,T010},
{-1},
{T003,T011,T010},
{-1},
{T002}
};

static int RC[22]={1,2,1,2,1,1,1,1,1,0,1,1,3,4,0,1,1,2,0,3,0,1};

#define Vvi s->V[s->vi]

/* Issue #2 Pass 6: name+adverb lookup is gone -- the lexer no longer
   emits names with embedded `'`/`/`/`\` and the parser composes adverbs
   onto values via the postfix-restructure path.  vlookup is now a thin
   scope_get wrapper.  vlookupav and wrap_lambda_av retired. */
static K vlookup(K x) {
  /* Fast path: a simple global name at top level (cs==gs) resolves straight
     from the global cache, skipping the scope_get -> scope_get_ call chain
     that otherwise only checks the same cache at its bottom. Same guard
     scope_get_ uses (s==gs, non-dotted). Misses fall through unchanged --
     scope_get_ still populates the cache on first reference. */
  if(cs==gs && 4==T(x)) {
    char *n=sk(x);
    if(*n!='.') { K r=gcache_get(n); if(r) return r; }
  }
  K r=scope_get(cs,x);
  return r?r:KERR_VALUE;
}
/* Capture a value operand into a derived-verb wrapper (0xda adverb-modified
   verb, 0xd7 over/scan-with-seed, etc).  An adverb/seed only meaningfully
   pairs with a verb, but the grammar tolerates a noun operand,
   so we still build the wrapper -- we just capture the
   operand BY VALUE when it isn't a function.  A borrowed reference to a live
   dict could otherwise be stored back into its own subtree (e.g. `o.a.a:o.a'`
   or `o.a.i:o.a\`/`o.a`\`), forming a reference cycle that the refcount GC can
   never reclaim.  ISF passes primitive verbs (<256) and the 0x40-tagged
   function family -- a shared verb ref can't close a cycle -- so only
   nouns/dicts copy; scalar seeds copy for free (kcp of an inline atom is a
   no-op).  Consumes a; returns the operand to store (caller owns it), or an
   error K if the copy failed. */
static K vcap(K a) { if(ISF(a)) return a; K c=kcp(a); _k(a); return c; }

static K vlookuprs(K x, K *rs) {
  K r=0,sc=cs,*ps;
  if(0x40!=s(x)) return KERR_VALUE;
  /* fast path: indexed locals (type 1) go directly to scope_get */
  if(4!=T(x)) {
    r=scope_get(cs,x);
    if(r) { *rs=cs; return r; }
    return KERR_VALUE;
  }
  char *n=sk(x);
  char *dot=strchr(n,'.');
  char base[256];

  /* for dotted names, extract base and look up path */
  if(dot && dot!=n && (size_t)(dot-n)<sizeof(base)-1) {
    memcpy(base,n,dot-n); base[dot-n]=0;
    while(sc!=null&&sc!=ks) {
      ps=px(sc);
      if(0x80!=s(ps[1])) break;
      r=dget(ps[1],sp(base));  /* look for base "d" */
      if(r) {
        /* found base, now traverse path */
        *rs=sc;
        char *p=dot;
        while(*++p) {
          char *p2=strchr(p,'.');
          size_t len=p2?(size_t)(p2-p):strlen(p);
          if(len>=sizeof(base)) { _k(r); return KERR_LENGTH; }
          memcpy(base,p,len); base[len]=0;
          if(0x80!=s(r)) { _k(r); return KERR_VALUE; }  /* not a dict - treat as not found */
          K t=dget(r,sp(base));
          _k(r);
          if(!t) return KERR_VALUE;
          r=t;
          if(!p2) break;
          p=p2;
        }
        return r;
      }
      if(null==ps[2]) sc=ps[0];
      else break;
    }
  } else {
    /* simple name */
    while(sc!=null&&sc!=ks) {
      ps=px(sc);
      if(0x80!=s(ps[1])) break;
      r=dget(ps[1],n);
      if(r) { *rs=sc; break; }
      if(null==ps[2]) sc=ps[0];
      else break;
    }
  }
  if(!r) {
    r=scope_get(gs,x);
    if(!E(r)) *rs=gs;
  }
  return r?r:KERR_VALUE;
}

/* Pick the scope an assignment through a resolved name should write to.
   vlookuprs returns the scope the name was FOUND in, which is not the scope to
   WRITE to:
   - found in cs: a local of this frame shadows the global (`{c:5;c::6}` keeps
     c local) -- write it.
   - found in a closure parent: mutate it in place (gk closures).
   - found in a non-closure lambda parent: the name is that frame's local, so
     take a local copy rather than reaching into a caller.
   - found in ANY namespace scope (including gs): the fn's own directory owns
     the global, so redirect to scope_home().  Previously a namespace scope that
     was not the current gs fell into the non-closure branch below and the
     write was discarded with the call frame -- a namespaced counter (`c+:1`)
     silently never advanced. */
static K asnrs(K rs) {
  K *prs;
  if(rs==cs) return cs;
  if(rs==gs) return scope_home();
  prs=px(rs);
  if(null!=prs[2]) return scope_home();
  if(!ik(prs[3])) return cs;
  return rs;
}

/*  v: error
   x0: (values;index;stmt;line;file;gline;ggline)
    i: index */
static void printerror(K v, K x0, int i) {
  K *px0=px(x0),*ps;
  int *pindex=px(px0[1]);
  int *pline=px(px0[3]);
  char *pfile=px(px0[4]);
  char *ss0,*ss;
  int n;
  if(fnestacki>=0 && !opencode) { /* in lambda */
    K *pf=px(fnestack[fnestacki]);
    K ffs=ksplit(px(pf[0]),"\r\n");
    K f0=((K*)px(ffs))[0];
    char *ff0=px(f0);
    if(pline[i]) { /* multiline lambda */
      if(strlen(pfile)) {
        i32 base=ik(px0[6]);
        if(base<0) {
          fprintf(stderr,"%s ... + %d from %s:%d\n",ff0,pline[i],pfile,-base);
          LOADLINE=-base;
        }
        else {
          fprintf(stderr,"%s ... + %d in %s:%d\n",ff0,pline[i],pfile,1+pline[i]+base);
          LOADLINE=1+pline[i]+base;
        }
      }
      else fprintf(stderr,"%s ... + %d\n",ff0,pline[i]);
      kprint(v,"","\n","");
      if(pline[i]<(int)n(px0[2])) {
        ps=px(px0[2]);
        ss=px(ps[pline[i]]);
        fprintf(stderr,"%s\n",ss);
      }
      i(pindex[i],putc(' ',stderr)); putc('^',stderr); putc('\n',stderr);
    }
    else { /* single line lambda */
      if(strlen(pfile)) {
        i32 base=ik(px0[6]);
        if(base<0) { fprintf(stderr,"from %s:%d\n",pfile,-base); LOADLINE=-base; }
        else { fprintf(stderr,"in %s:%d\n",pfile,1+base); LOADLINE=1+base; }
      }
      kprint(v,"","\n","");
      fprintf(stderr,"%s\n",ff0);
      // if ff0 has args like {[a;b;c]a+b+c+`}
      // have to advance the error indicator by the length of [a;b;c]
      n=0;
      if(*ff0=='{') { ++n; ++ff0; }
      while(*ff0&&isspace((unsigned char)*ff0)) { ++n; ++ff0; }
      if(*ff0=='[') {
        ++n; ++ff0;
        while(*ff0 && *ff0!=']') { ++ff0; ++n; }
        ++n;
      }
      i(n+pindex[i],putc(' ',stderr)); putc('^',stderr); putc('\n',stderr);
    }
    _k(ffs);
  }
  else if((inkl&&!inpl)||inpl) {
    ss0="linenotfound";
    i32 i5=ik(px0[5]);
    if(i5>=0 && (u64)i5<n(px0[2])) {
      K s0=((K*)px(px0[2]))[i5];
      ss0=px(s0);
    }
    if(pline[i]!=i5) { /* multiline list */
      if(strlen(pfile)) {
        fprintf(stderr,"%s ... + %d in %s:%d\n",ss0,pline[i]-i5,pfile,1+pline[i]+ik(px0[6]));
        LOADLINE=1+pline[i];
      }
      else fprintf(stderr,"%s ... + %d\n",ss0,pline[i]);
      kprint(v,"","\n","");
      if(pline[i]<(int)n(px0[2])) {
        ps=px(px0[2]);
        ss=px(ps[pline[i]]);
        fprintf(stderr,"%s\n",ss);
      }
      i(pindex[i],putc(' ',stderr)); putc('^',stderr); putc('\n',stderr);
    }
    else { /* single line list */
      if(strlen(pfile)) {
        fprintf(stderr,"in %s:%d\n",pfile,1+ik(px0[6]));
        LOADLINE=1+pline[i];
      }
      kprint(v,"","\n","");
      fprintf(stderr,"%s\n",ss0);
      i(pindex[i],putc(' ',stderr)); putc('^',stderr); putc('\n',stderr);
    }
  }
  else { /* open code */
    if(strlen(pfile)) {
      fprintf(stderr,"in %s:%d\n",pfile,1+pline[i]+ik(px0[6]));
      LOADLINE=1+pline[i];
    }
    kprint(v,"","\n","");
    if(pline[i]<(int)n(px0[2])) {
      ps=px(px0[2]);
      ss=px(ps[pline[i]]);
      fprintf(stderr,"%s\n",ss);
    }
    i(pindex[i],putc(' ',stderr)); putc('^',stderr); putc('\n',stderr);
  }
}

static inline K reduce(K x);
static K rl(K x, K t) {
  K r,a,*pr,*px,p;
  int q;
  i64 i;
  px=px(x);
  if(0x41==s(x) && 0==nx) { /* [] -> [nul] */
    r=tn(0,1);
    ((K*)px(r))[0]=null;
    _k(x);
    RETURN=0;
    return st(t,r);
  }
  else if(0x42==s(x) && 1==nx) { /* (1) -> 1 */
    K p0=k_(px[0]);   /* printerror below reads px[0], but _k(x) frees it; retain */
    r=pgreduce_(px[0],&q);
    _k(x);
    if(!r&&t==0) r=null;
    else if(!r&&t==0x81) r=inull;
    if(r && E(r)&&!strcmp(sk(r),"value")) {
      if(EFLAG&&!EXIT&&!SIGNAL&&strcmp(sk(r),"abort")) {
        printerror(r,p0,0);
        ++ecount;
        r=repl();
      }
    } // note: when running like "./gk < file", repl() can return anything
    _k(p0);
    if(E(r)||EXIT) return r;
    if(s(r)&&T(r)==0&&((ko*)(b(48)&r))->r) {
      p=kcp(r); _k(r); r=p;
    }
    if(r<EMAX) r=kerror(E[r]);
    //if(r && E(r)) {
    //  _k(x); _k(r);
    //  return a;
    //}
    RETURN=0;
    return r;
  }
  else {
    r=tn(0,nx);
    if(nx) {
      pr=px(r);
      for(i=nx-1;i>=0;--i) {
        K stmt=px[i];
        K *pstmt=px(stmt);
        K vals=pstmt[0];
        /* fast path: single-token sub-statement avoids pgreduce_ recursion.
           handles the common f[a;b;c] / f[1;2;3] / f[c] cases inline. */
        if(n(vals)==1) {
          K v=((K*)px(vals))[0];
          if(0==s(v)) { a=k_(v); q=0; }
          else if(0x40==s(v)) {
            a=vlookup(v);
            if(a && s(a)) a=reduce(a);
            if(a && a<EMAX) a=kerror(E[a]);
            if(a && E(a) && EFLAG && !EXIT && !SIGNAL && strcmp(sk(a),"abort")) {
              printerror(a,stmt,0);
              ++ecount;
              a=repl();
            }
            q=0;
          }
          else {
            a=pgreduce_(stmt,&q);
          }
        }
        else {
          a=pgreduce_(stmt,&q);
        }
        if(!a&&t==0) a=null;
        else if(!a&&t==0x81) a=inull;
        if(a && E(a)&&!strcmp(sk(a),"value")) {
          if(EFLAG&&!EXIT&&!SIGNAL&&strcmp(sk(a),"abort")) {
            printerror(a,stmt,0);
            ++ecount;
            a=repl();
          }
        } // note: when running like "./gk < file", repl() can return anything
        if(E(a)||EXIT){_k(r);_k(x);RETURN=0;return a;}
        if(s(a)&&T(a)==0&&((ko*)(b(48)&a))->r) {
          p=kcp(a); _k(a); a=p;
        }
        if(a<EMAX) a=kerror(E[a]);
        if(a && E(a)) {
          _k(x); _k(r);
          return a;
        }
        pr[nx-i-1]=a;
      }
    }
    quiet=0;
    _k(x);
    RETURN=0;
    return st(t,r);
  }
}

static K assign(K d, K i, K y, int disc) {
  K r=0,p=0,t=0,v=d,rs=0;
  int rredir=0,deep=0,undef=0;
  if(!d||!i||!y) { _k(d); d=KERR_TYPE; goto cleanup; }
  if(0x40!=s(d)) { _k(d); d=KERR_TYPE; goto cleanup; }
  d=vlookuprs(d,&rs);
  if(d==KERR_VALUE) {
    /* d not found.  An undefined name is nul, and nul amends as the empty
       dict (k.c, note above hget), whatever the index: d[`a]:1 and d[`a`b]:1 2
       made the dict here, d[`a;`b]:1 was a value error. */
    rs=scope_home(); d=dnew(); undef=1;
  }
  else if(rs) { K rsf=rs; rs=asnrs(rsf); rredir=(rs!=rsf); }  /* d[`a]:1 resolved in a parent/namespace scope */
  if(E(d)) goto cleanup;
  if(6==T(d)) { d=dnew(); undef=1; }  /* a name that holds nul is the same target as one that does not exist (it was a type error) */
  if(s(d)!=0x80 && T(d)>0) { _k(d); d=KERR_TYPE; goto cleanup; }
  if(0x40==s(i)) { i=vlookup(i); if(E(i)) { _k(d); d=i; goto cleanup; } }
  if(0x40==s(y)) { y=vlookup(y); if(E(y)) { _k(d); d=y; goto cleanup; } }
  /* Indexed slots may hold any ordinary noun or callable value.  The old
     c3-only exception admitted literal lambdas but rejected projections and
     compositions even though they are first-class values everywhere else. */
  if(s(y)&&s(y)!=0x80&&!ISF(y)) { _k(d); d=KERR_TYPE; goto cleanup; }
  if(s(i)&&0x81!=s(i)) { _k(d); d=KERR_TYPE; goto cleanup; }
  ko *kd=(ko*)(b(48)&d);
  if(kd->r>1 || (rredir && kd->r)) { /* copy on write; also when the write is
      redirected away from the found binding (non-closure parent / namespace
      redirect) -- that binding survives the assign, so the amend below must
      not touch it in place even at refcount 1 */
    --kd->r;
    d=kcp(d); if(E(d)) goto cleanup;
  }

  deep=s(i)&&0x81==s(i);
  K sel=disc?0:k_(i);  /* amend consumes i; retain it for the post-write selection */
  if(deep) r=kamend4(d,b(48)&i,0,k_(y));
  else r=kamendi4(d,i,0,k_(y));
  if(E(r)||EXIT) { _k(sel); _k(y); return r; }
  if(disc) t=null;  /* statement position: the caller frees the value unread */
  else {
    /* Indexed assignment returns the selected region after write-back.  This
       exposes scalar broadcast (d[]:5 -> one 5 per selected item) and the
       final value at repeated indices, matching the read side. */
    t=kq(deep?11:13,k_(r),deep?(b(48)&sel):sel);  /* deep path uses .; one-level selection uses @ */
    if(E(t)||EXIT) {
      /* selection failure (an index the amend tolerated as a no-op, or the
         stack margin) must not discard the completed write -- in-place amends
         are already visible.  Store r and fall back to the pre-5.2.2
         contract: the assigned value. */
      if(t>=256) _k(t);
      t=y; y=0;
    }
  }
  if(undef && dempty(r)) { _k(r); r=null; }  /* nothing was put in: the name is nul, not an empty dict */
  if(v) p=scope_set(rs,v,r);
  if(E(p)) { _k(t); _k(y); return p; }  /* r already freed by scope_set */
  _k(p);
  _k(y);
  return t;

cleanup:
  _k(i); _k(y);
  return d;
}

/* resolve predefined.
   Issue #2 Pass 6: post-pass-6 names never carry adverb suffixes, so
   the av-split path is gone -- look up the name verbatim, copy the
   lambda, and stamp valence for monad-promoted entries.  The legacy
   pf[3] av slot has been removed; pf[3] now holds valence.
   Body lives in fn.c (fnpd) so fe() can resolve the same subtypes when
   they arrive as values (e.g. fetched from .r). */
static K rpd(K x) { return fnpd(x); }

static inline K r41(K x);

/* Indexed-target twin of the c==64 0x44 branch, for the assign-lookahead
   sites (f[i]:draw, d[`k]:+/, c[0]:5 sin/, ...): resolve the index list and
   run assign().  Consumes a (the 0x44 node) and y.  Sets *quiet like the 64
   handler does. */
static K assign44(K a, K y, int *quiet) {
  K p,r,*pa=px(a);
  if(0x41==s(pa[1])) { p=r41(k_(pa[1])); if(E(p)||EXIT) { _k(a); _k(y); return p; } }
  else if(0x81==s(pa[1])) p=k_(pa[1]);
  else { _k(a); _k(y); return KERR_TYPE; }
  K *pp=px(p);
  if(n(p)==1) r=assign(k_(pa[0]),k_(pp[0]),y,0);
  else if(n(p)) r=assign(k_(pa[0]),k_(p),y,0);
  else r=assign(k_(pa[0]),null,y,0);
  if(!E(r)) *quiet=1;
  _k(a); _k(p);
  return r;
}
static K rc5(K x);
static inline K r42(K x);
static K r44(K x) {
  K r,t;
  char avb[256],*av=avb;

  K *px=px(x);
  K f0=px[0];
  K x1_=px[1];

  /* $[c;t;f] and do/while/if in operand position (e.g. $[1;`t;`f],"x")
     arrive here as a call node; standalone they never reach r44 (pgreduce
     handles them at the c%32==19 / 0xd1-0xd3 cases). Their bracket group
     must stay UNREDUCED -- cond branches and loop bodies evaluate lazily --
     so route to the same evaluators the standalone path uses BEFORE the
     eager arg-reduce below. A raw-char head (f0<256) can only be a verb;
     error Ks are all < EMAX. */
  if('$'==f0 && (0x41==s(x1_)||0x81==s(x1_)) && n(x1_)>2) {
    r=cond_(x1_);
    _k(x);
    return r;
  }
  if((0xd1==s(f0)||0xd2==s(f0)||0xd3==s(f0)) && (0x41==s(x1_)||0x81==s(x1_))) {
    r=builtin(f0,0,k_(x1_));
    _k(x);
    return r;
  }

  /* The assign verbs ':' and '::' never take a bracket RHS */
  if(':'==f0 || 0x82==s(f0)) { _k(x); return KERR_PARSE; }

  /* fast path: f[a;b;...] where f is a simple variable resolving to a
     0xc3 lambda, 0xd9 projection, or 0xda wrapper, and the param list
     is 0x41 or 0x81.  Bypasses avb/strlen/strchr/snprintf and the
     fe() dispatch.  0xc4 retired in Pass 4. */
  if(0x40==s(f0) && 4==T(f0) && (0x41==s(x1_) || 0x81==s(x1_))) {
    char *skf=sk(f0);
    if(skf[0]) {
      K f=scope_get(cs,f0);
      if(f && !E(f) && (0xc3==s(f) || 0xd9==s(f) || 0xda==s(f))) {
        K x2;
        if(0x41==s(x1_)) {
          x2=r41(k_(x1_));
          if(E(x2)||EXIT) { _k(f); _k(x); return x2; }
        }
        else x2=k_(x1_);
        /* fast lambda apply: skip fne/fne_/pgreduce wrappers when:
           f is 0xc3, no adverbs, valence matches, no inulls,
           and scope dict isn't closure-pending. fne_fast gate
           is intentionally 0xc3-only -- 0xda (post-Pass-2b
           producer flip) and 0xd9 (post-Pass-3b-5) take the
           fapply slow path. */
        K *pf=px(f);
        u64 nx2=n(x2);
        if(0xc3==s(f) && 0x81==s(x2)) {
          u64 nval=(u64)FN_VALENCE(pf[3]);
          if(nx2==nval && 6!=T(pf[2])) {
            K *pxk=px(x2);
            int has_inull=0;
            for(u64 i=0;i<nx2;++i) if(pxk[i]==inull) { has_inull=1; break; }
            if(!has_inull) {
              r=fne_fast(f,x2);
              _k(x);
              return r;
            }
          }
        }
        r=fapply(f,x2,0);
        _k(x);
        return r;
      }
      if(f && !E(f)) _k(f);
    }
  }

  *av=0;
  K f=k_(f0);
  K x1=k_(x1_);
  K x2=0,*px2;

  if(0x40==s(x1)) {
    K *px1=px(x1);
    x2=tn(0,n(x1)); px2=px(x2);
    for(u64 i=0;i<n(x1);++i) {
      t=0x41==s(px1[i])?r41(k_(px1[i])):k_(px1[i]);
      if(E(t)||EXIT) { _k(f); _k(x1); _k(x2); _k(x); return t; }
      px2[i]=t;
    }
  }
  else if(0x41==s(x1))  {
    x2=r41(k_(x1));
    if(E(x2)||EXIT) { _k(f); _k(x1); _k(x); return x2; }
    px2=px(x2);
  }
  else if(0x81==s(x1)) {
    x2=k_(x1);
    px2=px(x2);
  }

  /* resolve predefined */
  if(0xca==s(f) || 0xc9==s(f) || 0xcb==s(f)) {
    f=rpd(f);
    if(E(f)||EXIT) { _k(x1); _k(x2); _k(x); return f; }
  }

  /* Issue #2 Pass 6: names never carry adverbs.  Just resolve. */
  if(0x40==s(f)) {
    f=vlookup(f);
    if(E(f)) { _k(x1); _k(x2); _k(x); return f; }
  }
  else if(0xc5==s(f)) {
    f=rc5(f);
    if(E(f)) { _k(x1); _k(x2); _k(x); return f; }
  }
  else if(0x44==s(f)) {
    f=r44(f);
    if(E(f)) { _k(x1); _k(x2); _k(x); return f; }
  }
  else if(0x42==s(f)) {  /* a parenthesised head: (m)[1][0] */
    f=r42(f);
    if(E(f)||EXIT) { _k(x1); _k(x2); _k(x); return f; }
  }

  /* An undefined symbol handle resolves to nul, exactly as `undef 1 does via
     r40 in the juxtaposition path.  Without this the symbol atom falls through
     to dot(), whose undefined-name sentinel makes it index the SYMBOL, giving
     `undef[1] a rank error where `undef 1 gives 1. */
  if(4==T(f)&&!s(f)) {
    K fv=scope_get(cs,f);
    if(E(fv)) { _k(f); f=null; }   /* 0 (not found) and error codes alike */
    else _k(fv);
  }

  if(f<256) f=t(1,st(0xc0,strchr(P,f)-P+32));
  if(0x40==s(x1)) { /* f[1][2] */
    r=f;
    for(u64 i=0;i<n(x1);++i) {
      K x3=px2[i];
      K *px3=px(x3);
      if(ISF(r)) {
        if(n(x3)==1) r=fe(r,0,k_(px3[0]),av);
        else if(n(x3)==2) r=fe(r,k_(px3[0]),k_(px3[1]),av);
        else r=fe(r,0,k_(x3),av);
      }
      else {
        if(n(x1)==1) r=kq(13,r,k_(px3[0]));
        else r=kq(11,r,b(48)&k_(x3)); /* f . x */
      }
      if(E(r)||EXIT) { _k(x1); _k(x2); _k(x); return r; }
    }
  }
  else if(0x41==s(x1)||0x81==s(x1))  { /* f[1] */
    if(ISF(f)) {
      if(n(x1)==1) r=fe(f,0,k_(px2[0]),av);
      else if(n(x1)==2) r=fe(f,k_(px2[0]),k_(px2[1]),av);
      else r=fe(f,0,k_(x2),av);
    }
    else {
      /* null is exempt from the atom rank-out: nul is the identity VECTOR, so
         nul[1] indexes it and yields 1, exactly as nul 1 does.  Every other
         atom ranks under any index -- see the nul notes in doc/ref.md. */
      if(4==T(f)&&!s(f)) r=kq(11,f,b(48)&k_(x2)); /* `a . path */
      else if(T(f)>0&&f!=null) { _k(f); r=KERR_RANK; }
      else if(n(x1)==1) r=kq(13,f,k_(px2[0])); /* f @ x */
      else r=kq(11,f,b(48)&k_(x2)); /* f . x */
    }
  }
  else r=kq(13,f,k_(x2)); /* f @ x */

  _k(x1);
  _k(x2);
  _k(x);
  return r;
}

static K rd0(K x) {
  /* Resolve on a PRIVATE copy.  x is normally a bytecode token shared with
     the lambda body that holds it (pgreduce pushes tokens by reference), and
     the seed is looked up in the CALLER's scope: writing the value back into
     the shared token baked the first call's seed into every later call --
     f:{(x,)"a"}; f"1"; f"2" gave "1a" twice (v5.0.6 through v5.3.0; reported
     by bleedsa as a stale path prefix).  ko.r counts holders beyond the
     first (_k frees at r==0), so r>0 means shared; a uniquely owned x, the
     result of an earlier reduction, is still resolved in place. */
  ko *kx=(ko*)(b(48)&x);
  if(kx->r>0) {
    /* Shallow copy: rd0 only ever replaces a slot, so the pair is private
       and the slots stay shared until they are.  (kcp cannot copy a raw
       name token, and would deep-copy the verb for nothing.) */
    K *po=px(x); i64 nn=n(x);
    K c=tn(0,nn); K *pc=px(c);
    for(i64 i=0;i<nn;++i) pc[i]=k_(po[i]);
    _k(x);
    x=st(0xd0,c);
  }
  K *px=px(x);
  if(0x42==s(px[0])) {
    K t=rl(k_(px[0]),0);
    if(E(t)||EXIT) { _k(x); return t; }
    K p=kcp(t); _k(t);
    if(E(p)) { _k(x); return p; }
    _k(px[0]);
    px[0]=p;
  }
  else if(0x40==s(px[0])) {
    K t=vlookup(px[0]);
    if(E(t)) { _k(x); return t; }
    K p=kcp(t); _k(t);
    if(E(p)) { _k(x); return p; }
    _k(px[0]);
    px[0]=p;
  }

  if(0xca==s(px[1]) || 0xc9==s(px[1]) || 0xcb==s(px[1])) {
    K f=rpd(px[1]);
    if(E(f)||EXIT) { _k(x); return f; }
    K p=kcp(f); _k(f);
    if(E(p)) { _k(x); return p; }
    _k(px[1]);
    px[1]=p;
  }
  else if(0xd1==s(px[1]) || 0xd2==s(px[1]) || 0xd3==s(px[1]) || 0xd8==s(px[1])) {
    _k(x);
    return KERR_PARSE;
  }
  /* A lambda-projection operand is a noun (see lambda_noun), so `g,` is the
     join-projection ,[g;].  Build the 0xd9 directly: the 0xd0 spelling has
     no literal source form, so its display could never re-parse.  0xda
     seconds stay 0xd0 -- that pairing is the seed channel (5+/). */
  if(lambda_noun(px[0]) && 0xda!=s(px[1])) {
    K vf=val(px[1]);
    if(!E(vf) && 2==ik(vf)) {
      _k(vf);
      K t=tn(0,2); K *pt=px(t);
      pt[0]=k_(px[0]); pt[1]=inull;
      K r=wrap_proj(k_(px[1]),st(0x81,t));
      _k(x);
      return r;
    }
    if(!E(vf)) _k(vf);
  }
  return x;
}

static K rc5(K x) {
  K *px=px(x);
  if(!n(x)) return x;            /* empty composition: px[0] would over-read */
  K f=px[0];
  if(T(f)>0) return x;           /* slot 0 must be the verb LIST, not an atom */
  K *pf=px(f);
  i64 nf=n(f);
  /* Members that must be resolved in the current scope -- fixed dyads
     (0xd0: `|x,` holds the NAME x), bracket projections (0x44: `draw[1]*+`
     evaluates its bound arguments here) and predefined names -- are
     resolved into a NEW verb list, never written back into x: x is normally
     a bytecode token shared with its lambda body, and an in-place write
     baked the first call's values into every later call ({(|x,)"a"} gave
     "a1" for x "2").  Nothing to resolve: x is returned untouched. */
  K nl=0,*pnl=0;
  for(i64 i=nf-1;i>=0;--i) {
    K t;
    if(0xd0==s(pf[i])) t=rd0(k_(pf[i]));
    else if(0x44==s(pf[i])) t=r44(k_(pf[i]));
    else if(0x42==s(pf[i])) {
      /* a value member, {x*2} abs floor: its value now, in this scope, held
         as a copy like the left operand of a 1+ (rd0) */
      t=rl(k_(pf[i]),0);
      if(!E(t) && !EXIT) { K c=kcp(t); _k(t); t=c; }
    }
    else if(0xca==s(pf[i])||0xc9==s(pf[i])||0xcb==s(pf[i])) t=rpd(pf[i]);
    else continue;
    if(E(t)||EXIT) { if(nl) _k(nl); _k(x); return t; }
    if(!nl) { nl=tn(0,nf); pnl=px(nl); for(i64 j=0;j<nf;++j) pnl[j]=k_(pf[j]); }
    _k(pnl[i]);
    pnl[i]=t;
  }
  if(!nl) return x;
  K nc=tn(0,n(x)); K *pnc=px(nc);
  pnc[0]=nl;
  for(i64 j=1;j<(i64)n(x);++j) pnc[j]=k_(px[j]);
  _k(x);
  return st(0xc5,nc);
}

static inline K r41(K x) {
  inpl=1;
  K r=rl(x,0x81);
  inpl=0;
  return r;
}
static inline K r42(K x) {
  inkl=1;
  K r=knorm(rl(x,0));
  inkl=0;
  return r;
}
static inline K r40(K x) {
  return vlookup(x);
}

// one-step reduction for certain subtypes
// if no reduction is needed, returns x unchanged
// caller must check E(x)
static inline K reduce(K x) {
  K r;
  switch(s(x)) {
  case 0x40: // variable
    r=r40(x); if(E(r)||EXIT) return r;
    return s(r)?reduce(r):r;
  case 0x41: return r41(x); // plist (unreduced)
  case 0x42: return r42(x); // klist (unreduced)
  case 0x44: return r44(x); // plist+adverbs
  case 0xc5: return rc5(x); // verb composition
  case 0xd0: return rd0(x); // fixed dyad
  case 0xc9: return rpd(x); // predefined monad
  case 0xca: return rpd(x); // predefined dyad
  case 0xcb: return rpd(x); // predefined triad
  default: return x;
  }
}

/* (a dict is indexed like a list: d/x and n d/x were rank errors here and in
   indexdo where the scan, which has no such test, worked -- d\x) */
static K indexconvergeover(K a, K x) {
  K r=0,e,p=0,q=0;
  if(0x80!=s(a)&&(s(a)||ta>0)) { _k(a); _k(x); return KERR_RANK; }
  q=k_(x);                    /* first */
  p=kq(13,k_(a),k_(x)); EC(p); /* previous */
  if(kcmpr(p,q)) {
    r=kq(13,k_(a),k_(p)); EC(r);
    while(kcmpr(r,q)&&kcmpr(r,p)) {
      _k(p);
      p=r;
      r=kq(13,k_(a),k_(p)); EC(r);
      if(STOP) { STOP=0; _k(p); _k(r); e=kerror("stop"); goto cleanup; }
    }
    _k(r);
    r=p;
  }
  else r=p;
  _k(q); _k(a); _k(x);
  return knorm(r);
cleanup:
  _k(p); _k(q); _k(a); _k(x);
  return e;
}
static K indexconvergescan(K a, K x) {
  K r=0,e,p=0,q=0,sr=0,*psr;
  i64 j=0,m=32;

  q=k_(x);                    /* first */
  p=kq(13,k_(a),k_(x)); EC(p); /* previous */
  sr=tn(0,m); psr=px(sr);
  psr[j++]=k_(q);
  if(kcmpr(p,q)) {
    psr[j++]=k_(p);
    r=kq(13,k_(a),p); EC(r);
    while(kcmpr(r,q)&&kcmpr(r,p)) {
      if(j==m) {
        if(m>=VMAX/2) { e=KERR_WSFULL; goto cleanup; }
        m<<=1; sr=kresize(sr,m); psr=px(sr);
      }
      psr[j++]=k_(r);
      p=r;
      r=kq(13,k_(a),p); EC(r);
      if(STOP) { STOP=0; e=kerror("stop"); goto cleanup; }
    }
    _k(q);
  }
  else { _k(p); _k(q); }
  _k(r);
  n(sr)=j; r=sr;
  _k(a); _k(x);
  return knorm(r);
cleanup:
  _k(q);
  _k(r);
  if(sr) { n(sr)=j; _k(sr); }
  _k(a); _k(x);
  return e;
}

/* do and while with a data verb: n v/x indexes v by x n times (v@v@...x),
   b v/x indexes while the monadic predicate b holds; \ keeps every step.
   c is an int or long count, or a monad (the predicate rule is
   overmonadb's: stop when the result matches 0 or 0j).  Consumes a, c, x. */
static int indexctl(K c) { return intatom(c) || (ISF(c) && 1==ik(val(c))); }
static int indexgo(K c, K r, i64 *i, K *e) {
  K p; i64 b;
  if(intatom(c)) return (*i)-->0;
  p=fe(k_(c),0,k_(r),"");
  if(E(p)) { *e=p; return 0; }
  b=!s(p)&&T(p)==1?ik(p):!s(p)&&T(p)==8?jk(p):1;
  _k(p);
  return b!=0;
}
K indexdo(K a, K c, K x, int scan) {
  K r=0,e=0,p=0,sr=0,*psr;
  i64 i=0,j=0,m=32;
  if(0x80!=s(a)&&(s(a)||ta>0)) { e=KERR_RANK; goto cleanup; }
  if(!indexctl(c)) { e=KERR_TYPE; goto cleanup; }
  if(intatom(c)) {
    i=T(c)==8?jk(c):ik(c);
    if(i<0) { e=kerror("domain"); goto cleanup; }
  }
  r=k_(x);
  if(scan) { sr=tn(0,m); psr=px(sr); psr[j++]=k_(r); }
  while(indexgo(c,r,&i,&e)) {
    p=kq(13,k_(a),k_(r)); EC(p);
    _k(r); r=p;
    if(scan) {
      if(j==m) {
        if(m>=VMAX/2) { e=KERR_WSFULL; goto cleanup; }
        m<<=1; sr=kresize(sr,m); psr=px(sr);
      }
      psr[j++]=k_(r);
    }
    if(STOP) { STOP=0; e=kerror("stop"); goto cleanup; }
    if(EXIT) { e=kerror("abort"); goto cleanup; }
#ifdef FUZZING
    if(--gk_budget<0) { e=kerror("limit"); goto cleanup; }
#endif
  }
  if(e) goto cleanup;
  if(scan) { _k(r); n(sr)=j; r=sr; }
  _k(a); _k(c); _k(x);
  return knorm(r);
cleanup:
  _k(r);
  if(sr) { n(sr)=j; _k(sr); }
  _k(a); _k(c); _k(x);
  return e;
}
/* a data verb with / or \: the bracket pair v/[c;x] is do or while (a bad
   controller is a type error), anything else converges.  Consumes a and x. */
K indexadv(K a, K x, int scan) {
  if(0x81==s(x) && 2==n(x)) {
    K *q=px(x), c=k_(q[0]), y=k_(q[1]);
    _k(x);
    return indexdo(a,c,y,scan);
  }
  return scan?indexconvergescan(a,x):indexconvergeover(a,x);
}

static K A0[EVALDEPTH][256];

static int pending_postfix(K x);
/* n f\'x, b f/'x: a do count or a while test for a MONAD whose over or scan
   is followed by more adverbs.  The each pairs it with x and the over/scan
   reads it, as 2 f\'x is 2 f\x for each x.  Only an adverb string that ENDS
   in / or \ used to take a left argument at all, so the count was left behind
   (to index the result: a type error), a test was applied to the result
   ({x<5}f\'3 4 gave (1 0;1 0)), and the converge ran unbounded (2{x+1}\'0 1
   never returned).  Only what is certainly a controller is taken, an integer
   atom or a monadic function; any other left value stays put as before.
   Resolves the parked value in place; *err is set when that fails, the error
   being left in the slot. */
static int ctl_through_adverbs_(K *slot, int monad, const char *av, int assignment_target, int *err) {
  size_t n=av?strlen(av):0;
  *err=0;
  if(!monad || assignment_target || n<2 || '/'==av[n-1] || '\\'==av[n-1] || !strpbrk(av,"/\\")) return 0;
  if(pending_postfix(*slot)) return 0;
  if(s(*slot)) { K t=reduce(*slot); *slot=t; if(E(t)||EXIT) { *err=1; return 0; } }
  return indexctl(*slot);
}

/* A postfix node parked below the current application belongs to a pending
   outer head (`f'g'x`), not to the current verb as a dyadic left seed.  The
   parser can represent that pending postfix as a bare adverb, an adverb plus
   arguments, or a bracketed-adverb application. */
static int pending_postfix(K x) {
  return 0x85==s(x) || 0x45==s(x) || 0x43==s(x);
}

/* Is the value parked immediately below an inner application available as
   that application's left argument?  Function values are nouns too: whether
   the slot is an argument is determined by the INNER verb's valence, not by
   the slot's runtime type.  accepts_left is true for a dyad/ambivalent verb
   and for over/scan's count/predicate controller.  A pending postfix belongs
   to an outer head (`f'g'x`), and an assignment target belongs to `:`. */
static int left_arg_available_(K *slot, int accepts_left,
                               int assignment_target) {
  K x=*slot;
  return accepts_left && !assignment_target && !pending_postfix(x);
}

/* Raw-token lookahead used by the fusion hooks below.  Primitive tokens store
   32+their P-table index; an adverb-modified primitive is a 0xda wrapper. */
static int fusion_prim_token_(K x, int verb) {
  return 0xc0==s(x) && 32+verb==ck(x);
}
static int fusion_dyad_token_(K x, int verb) {
  return 0xc0==s(x) && 64+verb==ck(x);
}
static int fusion_modified_prim_(K x, int verb, char adverb) {
  K *p;
  if(0xda!=s(x) || n(x)<2) return 0;
  p=(K*)px(x);
  return fusion_prim_token_(p[0],verb)
      && T(p[1])==-3 && n(p[1])==1 && adverb==*(char*)px(p[1]);
}

/* A filter's left argument is parked below the comparison operands.  Plain
   values can be borrowed directly; a simple name is resolved through a new
   reference so declining the fast path leaves the evaluator stack intact.
   More involved delayed expressions fall through to the ordinary pipeline,
   preserving its evaluation/error order.  The caller owns the result. */
static K fusion_payload_(K x) {
  if(!s(x)) return k_(x);
  if(0x40==s(x)) return r40(k_(x));
  return 0;
}

/* In a multi-adverb chain, the final adverb determines whether the derived
   verb exposes over/scan's left controller slot (`3 f'/x`, for example). */
static int av_ends_overscan_(const char *av) {
  size_t n=av?strlen(av):0;
  return n && ('/'==av[n-1] || '\\'==av[n-1]);
}
/* A held monad made with over or scan (h:f\, h:v/) still takes a do count or
   a while test on its left, so an each after it has a left argument to pair:
   2 h'x is 2 h x for each x, as 2 f\'x is. */
static int held_takes_ctl_(K a, int va) {
  K *pw;
  if(1!=va || 0xda!=s(a)) return 0;
  pw=px(a);
  return -3==T(pw[1]) && n(pw[1]) && av_ends_overscan_((char*)px(pw[1]));
}

/* File-verb postfix-adverb application (0xcc monad `5:x`, 0xcd dyad
   `a 0:x`), kept out of pgreduce_ so its cases stay tiny.  A postfix adverb
   arrives as a 0x45(av,args) node (de-glued); strip the adverb, run the same
   arg conversion the inline non-adverb path uses, then dispatch via avdo
   (empty av -> builtin).  v is the (type-4) file verb, borrowed; a/b consumed. */
static K fileverb_mon(K v, K a) {
  char av[40]; av[0]=0;
  if(0x45==s(a)) {
    K *pav=px(a); K aav=pav[1];
    if(T(aav)==-3 && (u64)n(aav)<sizeof(av)) { memcpy(av,px(aav),n(aav)); av[n(aav)]=0; }
    K inner=k_(pav[2]); _k(a); a=inner;
  }
  if(s(a)) { a=reduce(a); if(E(a)||EXIT) return a; }
  if(s(a)==0x41) {
    a=r41(a); if(E(a)||EXIT) return a;
    if(n(a)==1) { K *pa=px(a); K q=pa[0]; pa[0]=0; _k(a); a=q; }
    else if(n(a)==0) { _k(a); a=null; }
  }
  else if(0x44==s(a)) { a=r44(a); if(E(a)||EXIT) return a; }
  else if(!VST(a)) { _k(a); return KERR_TYPE; }
  return *av ? avdo(k_(v),0,a,av) : builtin(k_(v),0,a);
}
static K fileverb_dyad(K v, K a, K b) {
  char av[40]; av[0]=0;
  if(0x45==s(b)) {
    K *pav=px(b); K bav=pav[1];
    if(T(bav)==-3 && (u64)n(bav)<sizeof(av)) { memcpy(av,px(bav),n(bav)); av[n(bav)]=0; }
    K inner=k_(pav[2]); _k(b); b=inner;
  }
  if(!a||!b) { _k(a); _k(b); return KERR_TYPE; }
  if(0x41==s(b)) { _k(a); _k(b); return KERR_TYPE; }
  if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); return b; } }
  if(s(a)) { a=reduce(a); if(E(a)||EXIT) { _k(b); return a; } }
  if(!VST(b)) { _k(a); _k(b); return KERR_TYPE; }
  return *av ? avdo(k_(v),a,b,av) : builtin(k_(v),a,b);
}

/* apply results for the operand stack: a 0x0 result (degenerate/nyi apply)
   is nul there, as rl() does -- consumers index it as a value
   (a[;]*:{(;{})[]'0}0, and the scan spelling a[;]*:{...}\2 3 0).  Not under
   EXIT: the bare-\ abort also travels as 0 and must stay one.  Every
   function/adverb-application result push in pgreduce_ goes through one of
   these wrappers; a new apply-result push site must too. */
static K vnul(K r) { return r||EXIT?r:null; }
static K fnep(K f, K x, char *av) { return vnul(fne(f,x,av)); }
static K fep(K f, K a, K x, char *av) { return vnul(fe(f,a,x,av)); }
static K avdop(K f, K a, K x, char *av) { return vnul(avdo(f,a,x,av)); }
static K overmonadnp(K f, K a, K x, char *av) { return vnul(overmonadn(f,a,x,av)); }
static K overmonadbp(K f, K a, K x, char *av) { return vnul(overmonadb(f,a,x,av)); }
static K scanmonadnp(K f, K a, K x, char *av) { return vnul(scanmonadn(f,a,x,av)); }
static K scanmonadbp(K f, K a, K x, char *av) { return vnul(scanmonadb(f,a,x,av)); }

/* 1 when every pending stack item in [base,top) is an assignable (bare name
   or indexed-name 0x44) and the token stream from toks[at] on has at least
   that many consecutive assign tokens (plain `:` 64 or compound 0xce): the
   names are all assignment targets (x:mul/1 2 3, r+:mul/1 2 3, y:x:mul/...),
   none is a left operand.  b:a mul/3 4 (two names, one assign) declines. */
static int all_assign_targets_(K *toks, K ntoks, K at, K *base, K *top) {
  K nasn=0, kk=at, *q;
  while(kk<ntoks && ((0xc0==s(toks[kk]) && 64==ik(toks[kk])) || 0xce==s(toks[kk]))) { ++nasn; ++kk; }
  for(q=base;q<top;q++) if(0x40!=s(*q) && 0x44!=s(*q)) return 0;
  return nasn >= (K)(top-base);
}

/* a statement's last item after the token loop, still a token, reduced to its value: a call
   node or a name with its error reported at token ei (the subconsole's substitute is then the
   value), anything else by one reduce step; a bare signal `'"msg"` / `'` raised; a plist or
   other non-value a parse error */
static K rlast(K v, K x0, int ei) {
  char *s; K p;
  if(!s(v)) return v;
  if(0x44==s(v)||0x40==s(v)) {
    v=0x44==s(v)?r44(v):r40(v);
    if(v && v<EMAX) v=kerror(E[v]);
    if(v && E(v) && EFLAG && !EXIT && !SIGNAL && strcmp(sk(v),"abort")) {
      printerror(v,x0,ei);
      ++ecount;
      v=repl();
    }
  }
  else {
    int e0=E(v);  /* already an error: the token loop reported it */
    v=reduce(v);
    if(v&&v<EMAX) v=kerror(E[v]);
    if(!e0 && v && E(v) && EFLAG && !EXIT && !SIGNAL && strcmp(sk(v),"abort")) {
      printerror(v,x0,ei);
      ++ecount;
      v=repl();
    }
  }
  if(0x45==s(v)) { /* '"error" */
    K *pv=px(v);
    K av=pv[1];
    K e=pv[2];
    s=px(av);
    if(!strcmp(s,"'") && T(e)==-3 && !s(e)) {
      SIGNAL=1;
      p=kerror(px(e));
      _k(v);
      v=p;
    }
    else { _k(v); v=kerror("parse"); }
  }
  else if(0x85==s(v)) { /* ' (signal null) */
    if(DEPTH==1&&!ecount) { _k(v); v=kerror("parse"); }
    else {
      s=px(v);
      if(!strcmp(s,"'")) { /* signal */
        SIGNAL=1;
        _k(v);
        v=kerror("");
      }
      else { _k(v); v=kerror("parse"); }
    }
  }
  else if(!VST(v)||0x81==s(v)) { _k(v); v=kerror("parse"); }
  return v;
}

K pgreduce_(K x0, int *qp) {
  char q,*mv;
  u8 c;
  size_t ma=2;
  static int d;
  int disc=pgdiscard; pgdiscard=0;  /* consume-on-entry: see the definition */
  K *pA=A0[d],*A2=0,*A=A0[d],v=0,i,a,*pa,b,*pb,xx,*pxk,f,p,*pp,t,*pt,a_;
  K *px0=px(x0);
  K x=px0[0]; K *px=px(x); /* values */
  int w,valence;
  if(STOP) { STOP=0; return kerror("stop"); }
  GK_WORK(1);
  if(++d>1+maxr || (!(d&7)&&stack_low())) { --d; return kerror("stack"); } /* must be one greater than fne_() */
  /* Value-stack depth is bounded by the token count: every branch below does
     at most one net push (*pA++) per token, so depth <= nx.  Allocate nx + a
     small pad (was nx*10, a 10x over-provision).  Statements with <= ~240
     tokens stay in the static A0[d] buffer (256 slots); only larger ones
     malloc -- so this also cuts the malloc rate for mid-size statements. */
  if(nx+16>256) {
    ma=nx+16;
    pA=A2=xmalloc(sizeof(K)*ma);
    A=A2;
  }
  for(i=0;i<nx;i++) {
    quiet=0; c=0; q=0;
    u64 si=s(px[i]);                 /* compute subtype once per token */
    if(0xc0==si) { v=px[i]; c=ck(px[i]); q=c>>5; }
    switch(q) {
    case 0:
      *pA++=v=px[i];
      switch(si) {                   /* == s(v); v==px[i] in case 0 */
      case 0xc3: case 0: case 0x40: case 0x41: case 0x81: k_(v); continue;
      case 0xc7: /* builtin dyad */
        if(pA<=A+1) { k_(v); continue; }
        /* Issue #2 Pass 6: lexer no longer slurps adverbs onto names.
           If a postfix adverb token follows, defer to case 7 so the
           juxt step wraps draw + 0x85 into 0xda(draw, av). */
        if(i<nx-1 && 0x85==s(px[i+1])) { k_(v); break; }
        --pA;
        b=*--pA;
        if(0x44==s(b)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f[i]:draw */
          ++i;
          *pA++=assign44(b,k_(v),&quiet);
          break;
        }
        if(0x40==s(b)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f:draw */
          ++i;
          p=scope_set(cs,b,k_(v));  /* add ref since v is borrowed from parse tree */
          if(E(p)) { *pA++=p; }
          else { *pA++=p; quiet=1; }
          break;
        }
        /* Issue #2 Pass 6: builtin with postfix adverb produces 0x45
           as `b` (e.g. `5 draw/ 10 10 10` -> stack=[5,0x45('/, vec)]).
           `v` is the bare verb (lexer no longer glues adverbs onto
           names), so call avdo(v, a, x, av) directly with the postfix
           adverb string.  If the adverb string is empty, fall back to
           plain builtin() (avdo must not be called with empty av). */
        if(0x45==s(b)) {
          K *pb=px(b);
          K bav=pb[1]; K bv=pb[2];
          char *bavp=(T(bav)==-3)?(char*)px(bav):"";
          if(s(bv)) { bv=reduce(k_(bv)); if(E(bv)||EXIT) { _k(b); *pA++=bv; break; } }
          else bv=k_(bv);
          /* Issue #2 Pass 6: don't consume a left value from the stack
             if the next token is a dyadic operator AND the stack only
             has one value -- that value belongs to the next op, not
             to us (e.g. `A - mul/B`: stack=[A] when mul runs, A is
             the left arg of `-`, not mul).  When two or more values
             are on the stack, pop the top one (it's our left arg)
             and leave the rest for outer ops (e.g. `1 + 2 sv' +|tt`:
             stack=[1,2] when sv runs, 2 is sv's left arg, 1 is +'s).
             Always pop for JUXT, ASSIGN, monadic, or end-of-stream. */
          /* Effective depth discounts assignment targets parked at the
             stack bottom (r,:LIT~lcm/...: stack=[r,LIT] but r belongs to
             the trailing assign token, so LIT is the dyad's left arg, not
             our seed).  Trailing assigns = 64/0xce tokens at stream end. */
          K natrail=0, nbot=0, nend=nx;
          while(nend>i+1 && 0x83==s(px[nend-1])) --nend;   /* skip stmt end markers */
          while(natrail<nend-1-i && ((0xc0==s(px[nend-1-natrail]) && 64==ik(px[nend-1-natrail]))
                                     || 0xce==s(px[nend-1-natrail]))) ++natrail;
          while(nbot<(K)(pA-A) && (0x40==s(A[nbot])||0x44==s(A[nbot]))) ++nbot;
          if(nbot>natrail) nbot=natrail;
          int next_is_dyad_op = (i<nx-1 && 0xc0==s(px[i+1])
                                 && ik(px[i+1])>=64 && ik(px[i+1])<96
                                 && ik(px[i+1])!=0xff
                                 && ik(px[i+1])!=64
                                 && (pA-A-(i64)nbot)<=1);
          if(0x81==s(bv) && n(bv)==2) {
            K *pbv=px(bv);
            *pA++ = *bavp ? avdo(k_(v),k_(pbv[0]),k_(pbv[1]),bavp)
                          : builtin(k_(v),k_(pbv[0]),k_(pbv[1]));
            _k(bv); _k(b);
          }
          else if(0x81==s(bv)) { _k(bv); _k(b); *pA++=KERR_VALENCE; }
          else if(pA>A && (0x40==s(pA[-1])||0x44==s(pA[-1])) && i+1<nx
                  && all_assign_targets_(px,nx,i+1,A,pA)) {
            /* x:mul/1 2 3 (and y:x:mul/...) -- the names below are all
               assignment targets, not left operands.  Apply with no left
               arg and push; the ASSIGN token(s) that follow bind the
               name(s) via the normal case-2 handler. */
            if(!VST(bv)) { _k(bv); _k(b); *pA++=KERR_TYPE; break; }
            *pA++ = *bavp ? avdo(k_(v),0,bv,bavp) : builtin(k_(v),0,bv);
            _k(b);
          }
          else if(pA>A && left_arg_available_(&pA[-1],1,
                  i+1<nx && all_assign_targets_(px,nx,i+1,A,pA)) && !next_is_dyad_op) {
            a=*--pA;
            if(s(a)) { a=reduce(a); if(E(a)||EXIT) { _k(bv); _k(b); *pA++=a; break; } }
            if(!VST(a)||!VST(bv)) { _k(a); _k(bv); _k(b); *pA++=KERR_TYPE; break; }
            *pA++ = *bavp ? avdo(k_(v),a,bv,bavp) : builtin(k_(v),a,bv);
            _k(b);
          }
          else {
            if(!VST(bv)) { _k(bv); _k(b); *pA++=KERR_TYPE; break; }
            *pA++ = *bavp ? avdo(k_(v),0,bv,bavp) : builtin(k_(v),0,bv);
            _k(b);
          }
          break;
        }
        if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(v); *pA++=b; break; } }
        if(0x81==s(b)&&n(b)==2) { K *pb=px(b); *pA++=builtin(v,k_(pb[0]),k_(pb[1])); _k(b); }
        else if(0x81==s(b)) { _k(b); *pA++=KERR_VALENCE; } /* valence */
        else if(pA>A && !pending_postfix(pA[-1])) {
          a=*--pA;
          if(0x44==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f[i]:draw 3 */
            ++i;
            if(!VST(b)) { _k(v); _k(a); _k(b); *pA++=KERR_TYPE; break; }
            t=builtin(v,0,b);
            if(E(t)||EXIT) { _k(a); *pA++=t; }
            else *pA++=assign44(a,t,&quiet);
            break;
          }
          if(0x40==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f:draw 3 */
            ++i;
            if(!VST(b)) { _k(v); _k(b); *pA++=KERR_TYPE; break; }
            t=builtin(v,0,b);
            if(E(t)||EXIT) *pA++=t;
            else {
              p=scope_set(cs,a,t);
              if(E(p)) { *pA++=p; }  /* t already freed by scope_set */
              else { *pA++=p; quiet=1; }
            }
            break;
          }
          if(s(a)) { a=reduce(a); if(E(a)||EXIT) { _k(v); _k(b); *pA++=a; break; } }
          if(!VST(a)||!VST(b)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
          else *pA++=builtin(v,a,b);
        }
        else {
          if(!VST(b)) { _k(b); *pA++=KERR_TYPE; break; }
          t=builtin(v,0,b);
          *pA++=t;
        }
        break;
      case 0xc6: /* builtin monad */
        if(pA<=A+1) { k_(v); break; } // no argument available
        if(pA<=A+2&&i<nx-1&&ik(px[i+1])==0xff) { k_(v); break; } // {x} abs 2
        /* (the old `strpbrk(sk(v),"/\\")` guard for glued `5 sin/2` is gone:
           builtins are de-glued and now int-index, so the name -- and any
           glued adverb -- no longer exists to test) */
        /* Issue #2 Pass 6: lexer no longer slurps adverbs onto names,
           so a postfix adverb token may follow.  Defer sin to case 7
           (juxtaposition) where sin + 0x85 becomes 0xda(sin,av). */
        if(i<nx-1 && 0x85==s(px[i+1])) { k_(v); break; }
        --pA;
        a=*--pA;
        if(0x44==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f[i]:sin */
          ++i;
          *pA++=assign44(a,k_(v),&quiet);
          break;
        }
        if(0x40==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f:+ */
          ++i;
          p=scope_set(cs,a,k_(v));  /* add ref since v is borrowed from parse tree */
          if(E(p)) { _k(a); *pA++=p; }
          else { *pA++=p; quiet=1; }
          break;
        }
        /* Issue #2 Pass 6: monadic builtin with postfix adverb produces
           0x45 as `a` (e.g. `abs'' (-2 -3;-4 -5.0)` -> stack=[0x45('',
           plist)]).  `v` is the bare verb (lexer no longer glues
           adverbs onto names), so call avdo(v, 0, x, av) directly with
           the postfix adverb string.  If the adverb string is empty,
           fall back to plain builtin() (avdo must not be called with
           empty av). */
        if(0x45==s(a)) {
          K *pav=px(a);
          K aav=pav[1]; K av_v=pav[2];
          char *aavp=(T(aav)==-3)?(char*)px(aav):"";
          if(s(av_v)) { av_v=reduce(k_(av_v)); if(E(av_v)||EXIT) { _k(a); *pA++=av_v; break; } }
          else av_v=k_(av_v);
          /* Issue #2 Pass 6: dyadic-juxt detection -- `5 sin/ 2` means
             "do sin 5 times starting from 2" (overmonadn) when next
             token is JUXT and a left seed is on stack.  Mirrors the
             dispatch in case 0xda (around line 1770-1786). */
          if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff
             && left_arg_available_(&pA[-1],1,
                  i+1<nx && all_assign_targets_(px,nx,i+1,A,pA))
             && av_ends_overscan_(aavp)) {
            ++i;
            K t0=*--pA;
            if(s(t0)) { t0=reduce(t0); if(E(t0)||EXIT) { _k(a); _k(av_v); *pA++=t0; break; } }
            if(!VST(t0)) { _k(a); _k(av_v); _k(t0); *pA++=KERR_TYPE; break; }
            K f=k_(v); /* bare sin (no av) for over/scan */
            if(s(t0)==0 && (T(t0)==1||T(t0)==8) && !strcmp(aavp,"/")) { *pA++=overmonadnp(f,t0,av_v,""); quiet=0; }
            else if(ISF(t0) && ik(val(t0))==1 && !strcmp(aavp,"/")) { *pA++=overmonadbp(f,t0,av_v,""); quiet=0; }
            else if(s(t0)==0 && (T(t0)==1||T(t0)==8) && !strcmp(aavp,"\\")) { *pA++=scanmonadnp(f,t0,av_v,""); quiet=0; }
            else if(ISF(t0) && ik(val(t0))==1 && !strcmp(aavp,"\\")) { *pA++=scanmonadbp(f,t0,av_v,""); quiet=0; }
            else { _k(f); _k(t0); _k(av_v); *pA++=KERR_TYPE; }
            _k(a);
            break;
          }
          if(0x81==s(av_v) && n(av_v)==1) {
            K *pavv=px(av_v);
            *pA++ = *aavp ? avdo(k_(v),0,k_(pavv[0]),aavp) : builtin(k_(v),0,k_(pavv[0]));
            _k(av_v); _k(a);
          }
          else if(0x81==s(av_v)) {
            /* multi-arg list to monadic builtin -- treat as the single
               argument (e.g. abs'' on (-2 -3;-4 -5.0) gets the whole
               packed list). */
            *pA++ = *aavp ? avdo(k_(v),0,av_v,aavp) : builtin(k_(v),0,av_v);
            _k(a);
          }
          else {
            if(!VST(av_v)) { _k(av_v); _k(a); *pA++=KERR_TYPE; break; }
            *pA++ = *aavp ? avdo(k_(v),0,av_v,aavp) : builtin(k_(v),0,av_v);
            _k(a);
          }
          break;
        }
        if(s(a)) { a=reduce(a); if(E(a)||EXIT) { *pA++=a; break; } }
        if(0x81==s(a)&&n(a)==1) { K *pa=px(a); *pA++=builtin(v,0,k_(pa[0])); _k(a); }
        else if(0x81==s(a)) { _k(a); *pA++=KERR_VALENCE; } /* valence */
        else if(!VST(a)) { _k(a); *pA++=KERR_TYPE; break; }
        else *pA++=builtin(v,0,a);
        break;
      case 0xd1: case 0xd2: case 0xd3: /* do while if */
        if(pA<=A+1) { k_(v); break; }
        --pA;
        a=*--pA;
        if(0x41==s(a)||0x81==s(a)) *pA++=builtin(v,0,a);
        else { _k(a); *pA++=KERR_PARSE; } /* parse */
        break;
      case 0xcc: /* 5:x */
        /* Keep the file verb available for case 7 to attach a following
           postfix adverb (`f:5:'`, `5:'[x]`), just as for 0xc6/0xc7 and
           the predefined functions below. */
        if(i<nx-1 && 0x85==s(px[i+1])) { k_(v); break; }
        if(pA<=A+1) { k_(v); break; }
        --pA;
        a=*--pA;
        if(0x44==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f[i]:0: */
          ++i;
          *pA++=assign44(a,k_(v),&quiet);
          break;
        }
        if(0x40==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f:0: */
          ++i;
          p=scope_set(cs,a,k_(v));  /* add ref since v is borrowed from parse tree */
          if(E(p)) { _k(a); *pA++=p; }
          else { *pA++=p; quiet=1; }
          break;
        }
        if(0x45==s(a)) { *pA++=loud(fileverb_mon(v,a)); break; } /* de-glued postfix adverb */
        if(s(a)) { a=reduce(a); if(E(a)||EXIT) { *pA++=a; break; } }
        if(s(a)==0x41) {
          a=r41(a); if(E(a)||EXIT) { *pA++=a; break; }
          if(n(a)==1) { K *pa=px(a); p=pa[0]; pa[0]=0; _k(a); a=p; }
          else if(n(a)==0) { _k(a); a=null; }
          *pA++=builtin(v,0,a);
        }
        else if(0x44==s(a)) {
          a=r44(a); if(E(a)||EXIT) { *pA++=a; break; }
          *pA++=builtin(v,0,a);
        }
        else if(!VST(a)) { _k(a); *pA++=KERR_TYPE; break; }
        else *pA++=builtin(v,0,a);
        break;
      case 0xcd: /* a 0:x */
        if(i<nx-1 && 0x85==s(px[i+1])) { k_(v); break; }
        if(pA<=A+2) { *pA++=KERR_VALENCE; break; }
        --pA;
        b=*--pA;
        a=*--pA;
        if(0x45==s(b)) { *pA++=loud(fileverb_dyad(v,a,b)); break; } /* de-glued postfix adverb */
        if(!a||!b) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        if(0x41==s(b)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
        if(s(a)) { a=reduce(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
        if(!VST(b)) { _k(a); _k(b); *pA++=KERR_TYPE; }
        else *pA++=builtin(v,a,b);
        break;
      case 0x82: /* a::1 or d[`a]::1 - resolve then modify */
        if(pA<=A+2) { k_(v); break; }
        --pA;
        b=*--pA;
        a=*--pA;
        if(!a||!b) { _k(a); _k(b); *pA++=KERR_TYPE; break; } /* backstop: never store/amend a NULL operand */
        /* a bare bracket group is not a value */
        if(0x41==s(b)) { _k(a); _k(b); *pA++=KERR_PARSE; break; }
        if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
        if(0x40==s(a)) { /* a::1 */
          if(!VST(b)) { _k(b); *pA++=KERR_PARSE; break; }
          K rs; K a_=vlookuprs(a,&rs);
          if(KERR_VALUE==a_) rs=scope_home();  /* not found → the fn's own directory */
          else if(E(a_)) { _k(b); *pA++=a_; break; }
          else {
            _k(a_);
            rs=asnrs(rs);
          }
          p=scope_set(rs,a,b);
          if(E(p)) { _k(a); *pA++=p; }
          else { *pA++=p; quiet=1; }
        }
        else if(0x44==s(a)) { /* d[`a]::1 */
          if(!VST(b)) { _k(a); _k(b); *pA++=KERR_PARSE; break; }
          pa=px(a);
          K target=pa[0]; K a_=k_(target); K i_=k_(pa[1]); _k(a);
          /* resolve index */
          if(0x41==s(i_)) {
            if(n(i_)) {
              i_=r41(i_); if(E(i_)||EXIT) { _k(a_); _k(b); *pA++=i_; break; }
              if(0x81==s(i_)) i_=b(48)&i_;
            }
            else { _k(i_); i_=null; }
          }
          else if(0x81==s(i_)) {
            if(n(i_)) i_=b(48)&i_;
            else { _k(i_); i_=null; }
          }
          else { _k(a_); _k(i_); _k(b); *pA++=KERR_TYPE; break; }
          if(0x40!=s(a_)) { _k(a_); _k(i_); _k(b); *pA++=KERR_TYPE; break; }
          /* resolve base, apply closure check */
          K rs; if(KERR_VALUE==(a_=vlookuprs(a_,&rs))) { a_=null; rs=scope_home(); }
          if(E(a_)) { _k(b); _k(i_); *pA++=a_; break; }
          { K rsf=rs; rs=asnrs(rsf);
            /* redirected write (non-closure parent / namespace): the found
               binding survives, so kamend4 must not amend it in place */
            if(rs!=rsf && a_!=null && (T(a_)<=0||T(a_)==2) && ((ko*)(b(48)&a_))->r) {
              K a2=kcp(a_); _k(a_); a_=a2;
              if(E(a_)) { _k(b); _k(i_); *pA++=a_; break; }
            } }
          K r=kamend4(a_,k_(i_),0,k_(b));
          if(E(r)) { _k(i_); _k(b); *pA++=r; }
          else {
            u64 zi=i+1; while(zi<nx && 0x83==s(px[zi])) ++zi;
            if(disc&&zi>=nx) { _k(i_); t=null; }  /* statement position: value freed unread */
            else {
              /* :: changes the destination scope, not indexed assignment's
                 result: return the selected region after broadcast/write-back. */
              t=kq(11,k_(r),i_);
              /* selection failure must not discard the completed write:
                 fall back to the assigned value, the pre-5.2.2 contract */
              if(E(t)||EXIT) { if(t>=256) _k(t); t=k_(b); }
            }
            p=scope_set(rs,target,r);
            _k(b);
            if(E(p)) { _k(t); *pA++=p; }
            else { _k(p); *pA++=t; quiet=1; }
          }
        }
        else { _k(a); _k(b); *pA++=KERR_VALUE; break; }
        break;
      case 0xcf: /* a+: */
        if(pA<=A+1) { k_(v); break; }
        --pA;
        a=*--pA;
        if(0x40==s(a)) {
          K rs; if(KERR_VALUE==(a_=vlookuprs(a,&rs))) { a_=null; rs=scope_home(); }
          if(E(a_)) { *pA++=a_; break; }
          rs=asnrs(rs);
          t=kq(strchr(P,ik(v))-P,0,a_);
          if(E(t)||EXIT) { *pA++=t; break; };
          p=scope_set(rs,a,t);
          if(E(p)) { *pA++=p; }  /* t already freed by scope_set */
          else { *pA++=p; quiet=1; }
        }
        else if(0x44==s(a)) { /* a[0]-: - amend with the monad */
          pa=px(a);
          K target=pa[0]; K a_=k_(target); K i_=k_(pa[1]); _k(a);
          if(0x41==s(i_)) {
            if(n(i_)) {
              i_=r41(i_); if(E(i_)||EXIT) { _k(a_); *pA++=i_; break; }
              if(0x81==s(i_)) i_=b(48)&i_;
            }
            else { _k(i_); i_=null; }
          }
          else if(0x81==s(i_)) {
            if(n(i_)) i_=b(48)&i_;
            else { _k(i_); i_=null; }
          }
          else { _k(a_); _k(i_); *pA++=KERR_TYPE; break; }
          if(0x40!=s(a_)) { _k(a_); _k(i_); *pA++=KERR_TYPE; break; }
          // resolve, then apply closure check
          K rs; if(KERR_VALUE==(a_=vlookuprs(a_,&rs))) { a_=null; rs=scope_home(); }
          if(E(a_)) { _k(i_); *pA++=a_; break; }
          { K rsf=rs; rs=asnrs(rsf);
            /* redirected write (non-closure parent / namespace): the found
               binding survives, so kamend3 must not amend it in place */
            if(rs!=rsf && a_!=null && (T(a_)<=0||T(a_)==2) && ((ko*)(b(48)&a_))->r) {
              K a2=kcp(a_); _k(a_); a_=a2;
              if(E(a_)) { _k(i_); *pA++=a_; break; }
            } }
          K r=kamend3(a_,k_(i_),strchr(P,ik(v))-P);
          if(E(r)) { _k(i_); *pA++=r; }
          else {
            u64 zi=i+1; while(zi<nx && 0x83==s(px[zi])) ++zi;
            if(disc&&zi>=nx) { _k(i_); t=null; }  /* statement position: value freed unread */
            else {
              /* Compound assignment returns the selected values after the
                 complete amend (not the whole amended container). */
              t=kq(11,k_(r),i_);
              /* selection failure must not discard the completed write */
              if(E(t)||EXIT) { if(t>=256) _k(t); t=null; }
            }
            p=scope_set(rs,target,r);
            if(E(p)) { _k(t); *pA++=p; }  /* r already freed by scope_set */
            else { _k(p); *pA++=t; quiet=1; }
          }
        }
        else { _k(a); *pA++=KERR_VALUE; break; }
        break;
      case 0xce: /* a+:1 */
        if(pA<=A+2) {
          if(pA<=A+1) { k_(v); break; }
          *pA++=KERR_PARSE; break;
        }
        --pA;
        b=*--pA;
        a=*--pA;
        /* backstop: a raw-0 operand (error-0 / degenerate apply) would reach
           kamend4 as y and be indexed; treat it as the nul it is at top level,
           and keep propagating it under EXIT like the reduce error path */
        if(!b) { if(EXIT) { _k(a); *pA++=b; break; } b=null; }
        if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
        if(0x40==s(a)) {
          if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
          if(!VST(b)) { _k(b); *pA++=KERR_PARSE; break; }
          // resolve, then apply closure check
          K rs; if(KERR_VALUE==(a_=vlookuprs(a,&rs))) { a_=null; rs=scope_home(); }
          if(E(a_)) { _k(b); *pA++=a_; break; }
          rs=asnrs(rs);
          t=kq(strchr(P,ik(v))-P,a_,b);
          if(E(t)||EXIT) { *pA++=t; break; };
          p=scope_set(rs,a,t);
          if(E(p)) { *pA++=p; }  /* t already freed by scope_set */
          else { *pA++=p; quiet=1; }
        }
        else if(0x44==s(a)) {
          if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
          if(!VST(b)) { _k(a); _k(b); *pA++=KERR_PARSE; break; }
          pa=px(a);
          K target=pa[0]; K a_=k_(target); K i_=k_(pa[1]); _k(a);

          //if(0x41!=s(i_)) { _k(a_); _k(i_); _k(b); *pA++=KERR_TYPE; break; }
          if(0x41==s(i_)) {
            if(n(i_)) {
              i_=r41(i_); if(E(i_)||EXIT) { _k(a_); _k(b); *pA++=i_; break; }
              if(0x81==s(i_)) i_=b(48)&i_;
            }
            else { _k(i_); i_=null; }
          }
          else if(0x81==s(i_)) {
            if(n(i_)) i_=b(48)&i_;
            else { _k(i_); i_=null; }
          }
          else { _k(a_); _k(i_); _k(b); *pA++=KERR_TYPE; break; }

          if(0x40!=s(a_)) { _k(a_); _k(i_); _k(b); *pA++=KERR_TYPE; break; }
          // resolve, then apply closure check
          K rs; if(KERR_VALUE==(a_=vlookuprs(a_,&rs))) { a_=null; rs=scope_home(); }
          if(E(a_)) { _k(b); _k(i_); *pA++=a_; break; }
          { K rsf=rs; rs=asnrs(rsf);
            /* redirected write (non-closure parent / namespace): the found
               binding survives, so kamend4 must not amend it in place */
            if(rs!=rsf && a_!=null && (T(a_)<=0||T(a_)==2) && ((ko*)(b(48)&a_))->r) {
              K a2=kcp(a_); _k(a_); a_=a2;
              if(E(a_)) { _k(b); _k(i_); *pA++=a_; break; }
            } }
          /* Apply the compound verb at the leaves of the original path.  The
             old select/verb-each/replace lowering lost the path structure
             when a leaf changed shape: d[;0],:2 computed a matrix of 1 2s,
             then tried to replace each scalar slot with a row and raised
             length.  It also collapsed repeated indices instead of amending
             them successively.  kamend4 already implements both deep path
             scatter and duplicate-index semantics, so use it directly. */
          K r=kamend4(a_,k_(i_),strchr(P,ik(v))-P,b);
          if(E(r)) { _k(i_); *pA++=r; }
          else {
            u64 zi=i+1; while(zi<nx && 0x83==s(px[zi])) ++zi;
            if(disc&&zi>=nx) { _k(i_); t=null; }  /* statement position: value freed unread */
            else {
              /* Compound assignment returns the selected values after the
                 complete amend (not the whole amended container). */
              t=kq(11,k_(r),i_);
              /* selection failure must not discard the completed write */
              if(E(t)||EXIT) { if(t>=256) _k(t); t=null; }
            }
            p=scope_set(rs,target,r);
            if(E(p)) { _k(t); *pA++=p; }  /* r already freed by scope_set */
            else { _k(p); *pA++=t; quiet=1; }
          }
        }
        else { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        break;
      case 0xda: { /* (f;av) modified-verb wrapper. Inner f's encoding
                     records monad (code in [32,63]) vs dyad ([64,95])
                     intent, replacing the old 0xc1 / 0xc2 cases.
                     0xc7 inner = builtin-dyad-as-modified-monad
                     (e.g. draw/), replacing the old 0xdb case. */
        K *pw=px(v); K wf=pw[0];
        /* Pass 2b-step-4 / 3b-5 / Pass 4: 0xc3/0xd9 inner -- treat
           like a bare push: keep on stack and wait for more tokens
           (the 0xff dyad-juxt marker or args). Eager fe() here
           would skip dyadic-juxt detection in case 7 / line 1812.
           0xc4 retired in Pass 4. */
        if(0xc3==s(wf) || 0xd9==s(wf)) { k_(v); continue; }
        int dyad=0;
        if(0xc0==s(wf)) { u32 c=ck(wf); dyad=(c>=64); }
        /* 0xc7 inner is always monadic in Pass 1b (bc only wraps when
           a->a[0]==NULL); leave dyad=0. */
        if(dyad) {
          if(pA<=A+2) { k_(v); *pA++=KERR_PARSE; break; }
          --pA;
          b=*--pA;
          a=*--pA;
          if(!a||!b) { _k(a); _k(b); *pA++=KERR_PARSE; break; }
          if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
          if(s(a)) { a=reduce(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
          *pA++=fep(k_(v),a,b,"");
        }
        else {
          if(pA<=A+1) { k_(v); break; }
          --pA;
          b=*--pA;
          if(0x42==s(b)) { b=r42(b); if(E(b)||EXIT) { *pA++=b; break; } }
          /* The b:+' assignment lookahead from the old 0xc1 case --
             if next token is the dyad-juxt marker (0xc0 ik 64) and
             stack has only this name on it, we're assigning. */
          if(0x44==s(b)&&i+1<nx&&64==ik(px[i+1])
             &&(pA<=A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f[i]:+' */
            ++i;
            *pA++=assign44(b,k_(v),&quiet);
            break;
          }
          if(0x40==s(b)&&i+1<nx&&64==ik(px[i+1])) {
            if(pA<=A||all_assign_targets_(px,nx,i+2,A,pA)) {
              ++i;
              p=scope_set(cs,b,k_(v));
              if(E(p)) *pA++=p;
              else { *pA++=p; quiet=1; }
            }
            else {
              if(s(b)) { b=reduce(b); if(E(b)||EXIT) { *pA++=b; break; } }
              t=fep(k_(v),0,b,"");
              *pA++=t;
            }
          }
          else {
            if(s(b)) { b=reduce(b); if(E(b)||EXIT) { *pA++=b; break; } }
            if(composition_value(b)) {
              K cvl=tn(0,2); K *pcvl=px(cvl); pcvl[0]=k_(v); pcvl[1]=b;
              K cq=tn(0,2); K *pcq=px(cq); pcq[0]=cvl; pcq[1]=tn(3,0);
              *pA++=st(0xc5,cq);
            }
            else *pA++=fep(k_(v),0,b,"");
          }
        }
        break;
      }
      case 0xca: /* predefined dyad (in lin dv dvl ...) */
      case 0xc9: /* predefined monad (gtime ltime ...) */
      case 0xcb: /* predefined triad (ssr) */
        /* Like the 0xc6/0xc7 builtin cases above, leave a bare predefined
           function on the stack when its postfix adverb is the next token.
           Otherwise an assignment target already below it (`r:dv'[...]`)
           is mistaken for the function's argument and resolved, raising
           value before case 7 can wrap the function and adverb. */
        if(i<nx-1 && 0x85==s(px[i+1])) { k_(v); break; }
        f=rpd(v);
        if(E(f)||EXIT) { *pA++=f; break; }
        if(pA>A+1) {
          --pA;
          b=*--pA;
          if(0x44==s(b)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f[i]:gtime */
            ++i;
            *pA++=assign44(b,f,&quiet);
            break;
          }
          if(0x40==s(b)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f:gtime */
            ++i;
            p=scope_set(cs,b,f);
            if(E(p)) { *pA++=p; }  /* f already freed by scope_set */
            else { *pA++=p; quiet=1; }
            break;
          }
          /* Issue #2 Pass 6: predefined function with postfix adverb
             produces 0x45 as `b` (e.g. `q dv\ 0` -> stack=[q,0x45('\\,
             0)]).  Extract av and value, then call fne with av.  fne
             handles av propagation into pf[3]/avdo. */
          if(0x45==s(b)) {
            K *pb45=px(b);
            K bav=pb45[1]; K bv=pb45[2];
            char *bavp=(T(bav)==-3)?(char*)px(bav):"";
            if(s(bv)) { bv=reduce(k_(bv)); if(E(bv)||EXIT) { _k(f); _k(b); *pA++=bv; break; } }
            else bv=k_(bv);
            if(0x81==s(bv) && n(bv)==2) {
              *pA++=fnep(f,bv,bavp); _k(b);
            }
            else if(0x81==s(bv)) {
              valence=val(f);
              if((u32)valence==(u32)n(bv)) { *pA++=fnep(f,bv,bavp); _k(b); }
              else { _k(bv); _k(b); _k(f); *pA++=KERR_VALENCE; }
            }
            else if(pA>A && left_arg_available_(&pA[-1],
                    ik(val(f))==2 || (ik(val(f))==1 && av_ends_overscan_(bavp)),
                    i+1<nx && all_assign_targets_(px,nx,i+1,A,pA))) {
              a=*--pA;
              if(s(a)) { a=reduce(a); if(E(a)||EXIT) { _k(f); _k(bv); _k(b); *pA++=a; break; } }
              if(!VST(a)||!VST(bv)) { _k(a); _k(bv); _k(b); _k(f); *pA++=KERR_TYPE; break; }
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=a; pxk[1]=bv; n(xx)=2;
              *pA++=fnep(f,k_(xx),bavp);
              _k(a); _k(bv); _k(b); --paramsi;
            }
            else {
              if(!VST(bv)) { _k(bv); _k(b); _k(f); *pA++=KERR_TYPE; break; }
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=bv; n(xx)=1;
              *pA++=fnep(f,k_(xx),bavp);
              _k(bv); _k(b); --paramsi;
            }
            break;
          }
          if(0x40==s(b)) { b=r40(b); if(E(b)||EXIT) { _k(f); *pA++=b; break; } }
          if(0x42==s(b)) { b=r42(b); if(E(b)||EXIT) { _k(f); *pA++=b; break; } }
          if(0x41==s(b)) { b=r41(b); if(E(b)||EXIT) { _k(f); *pA++=b; break; } }
          if(0x81==s(b)) { *pA++=fnep(f,b,0); break; }
          else if(0x43==s(b)) { /* a[]'x */
            pb=px(b);
            K b0=k_(pb[0]); K b1=pb[1]; K b2=pb[2];
            if(!VST(b2)) { _k(f); _k(b); *pA++=KERR_TYPE; break; }
            if(0x41==s(b0)) { b0=r41(b0); if(E(b0)||EXIT) { *pA++=b0; _k(f); _k(b); break; } }
            if(0==n(b0)) { t=tn(0,1); pt=px(t); pt[0]=null; p=fne(f,t,0); }
            else p=fne(f,b0,0);
            if(0xc3==s(p)) *pA++=avdop(p,0,k_(b2),(char*)px(b1)); /* 0xc4 retired */
            else { _k(p); *pA++=KERR_TYPE; }
            _k(b);
            break;
          }
          else if(0xd0==s(b)) { _k(f); _k(b); *pA++=KERR_TYPE; break; }
          else if(0xc5==s(b)) { _k(f); _k(b); *pA++=KERR_TYPE; break; }
          else if(0x45==s(b)) { _k(f); _k(b); *pA++=KERR_TYPE; break; }
          else if(0x44==s(b)) { b=r44(b); if(E(b)||EXIT) { _k(f); *pA++=b; break; } }
          valence=val(f);
          if(valence==1) {
            if(0x85==s(b)) { _k(f); _k(b); *pA++=KERR_TYPE; break; }
            xx=params[paramsi++]; pxk=px(xx); pxk[0]=b; n(xx)=1;
            *pA++=fnep(f,k_(xx),0);
            _k(b); --paramsi;
          }
          else if(valence==2) {
            if(0==pA-A) {
              if(0x85==s(b)) { _k(f); _k(b); *pA++=KERR_TYPE; break; }
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=b; n(xx)=1;
              *pA++=fnep(f,k_(xx),0);
              _k(b); --paramsi;
            }
            else if(pA>A && !pending_postfix(pA[-1])) {
              a=*--pA;
              if(0x44==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f[i]:lin 1 2 3 */
                ++i;
                if(0x85==s(b)) { _k(f); _k(a); _k(b); *pA++=KERR_TYPE; break; }
                xx=params[paramsi++]; pxk=px(xx); pxk[0]=b; n(xx)=1;
                t=fne(f,k_(xx),0);
                _k(b); --paramsi;
                if(E(t)||EXIT) { _k(a); *pA++=t; }
                else *pA++=assign44(a,t,&quiet);
                break;
              }
              if(0x40==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f:lin 1 2 3 */
                ++i;
                if(0x85==s(b)) { _k(f); _k(b); *pA++=KERR_TYPE; break; }
                xx=params[paramsi++]; pxk=px(xx); pxk[0]=b; n(xx)=1;
                t=fne(f,k_(xx),0);
                _k(b); --paramsi;
                if(E(t)||EXIT) *pA++=t;
                else {
                  p=scope_set(cs,a,t);
                  if(E(p)) { *pA++=p; }  /* t already freed by scope_set */
                  else { *pA++=p; quiet=1; }
                }
                break;
              }
              if(s(a)) { a=reduce(a); if(E(a)||EXIT) { _k(f); _k(b); *pA++=a; break; } }
              if(!VST(b)) { _k(f); _k(a); _k(b); *pA++=KERR_TYPE; break; }
              if(!VST(a)) { _k(f); _k(a); _k(b); *pA++=KERR_TYPE; break; }
              if(0x85==s(a)||0x85==s(b)) { _k(f); _k(a); _k(b); *pA++=KERR_TYPE; break; }
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=a; pxk[1]=b; n(xx)=2;
              *pA++=fnep(f,k_(xx),0);
              _k(a); _k(b); --paramsi;
            }
            else {
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=b; n(xx)=1;
              *pA++=fnep(f,k_(xx),0);
              _k(b); --paramsi;
            }
          }
          else if(valence==3) {
            *pA++=KERR_PARSE; /* parse, ssr always handled in r44 */
            _k(f); _k(v); _k(b);
          }
        }
        else *pA++=f;
        break;
      case 0xd8:  /* trace */
        if(pA>A+1) {
          --pA;
          b=*--pA;
          if(s(b)) { b=reduce(b); if(E(b)||EXIT) { *pA++=b; break; } }
          kprint(k_(b),"","\n","");
          *pA++=b;
        }
        break;
      /* 0xdb retired in Pass 1b -- replaced by 0xda(0xc7,"...") */
      case 0xb0: { /* APPLY_N: f + N args are on the eval stack (from inline
                      RPN). The big win vs the old 0x44 path is that args
                      were evaluated in this same pgreduce_ frame -- no
                      recursive pgreduce_ entry per param, no
                      rl()/r41() unreduced-plist pass. To avoid making the
                      common-case slower than the old path, we use the
                      pre-allocated params[] pool (so no per-call tuple
                      allocation) and inline the f=0xc3-lambda fast path
                      (so no r44/fe/fne_/pgreduce wrapper overhead). */
        int N=ik(v);
        --pA; /* drop the just-pushed APPLY token (transient) */
        if(pA-A < N+1) { *pA++=KERR_PARSE; break; }
        pA -= N+1;
        K f_raw=pA[0];

        /* Borrow a pre-allocated 0x81 plist to hold reduced args.
           IMPORTANT: bump paramsi BEFORE entering the reduce loop --
           reduce(a) below can recursively trigger another APPLY_N
           that would re-borrow the same params[paramsi] slot and
           clobber our pxk entries (fuzz-found by afl).  Bumping
           paramsi first reserves our slot for the duration of the
           arg-reduce loop. */
        if(paramsi >= PARAMSMAX || N > 32) goto apply_n_fallback;
        K xx=params[paramsi]; K *pxk=px(xx);
        ++paramsi;
        K err=0;
        for(int j=0;j<N;j++) {
          K a=pA[1+j];
          if(s(a)) {
            a=reduce(a);
            if(a && a<EMAX) a=kerror(E[a]);
          }
          if(!a) a=null; /* a 0x0 (reduced-to-nothing / transient) arg is nul, as rl() does */
          /* Args may already be bare error K's pushed by an earlier
             token in this same frame (e.g. KERR_TYPE=3 from `2+\``).
             Errors have s==0, so the s(a) block above misses them.
             Detect unconditionally so the call propagates the error
             rather than feeding the lambda a malformed arg list. */
          if(a && E(a)) {
            err=a;
            for(int k=j+1;k<N;k++) _k(pA[1+k]);
            for(int k=0;k<j;k++) _k(pxk[k]);
            break;
          }
          pxk[j]=a;
        }
        if(err) { --paramsi; _k(f_raw); *pA++=err; break; }
        n(xx)=N;

        /* Resolve f. If f is a 0x40 var that resolves to a 0xc3 lambda
           with matching valence and no special-case markers, dispatch
           via fne_fast directly. Else release params[] borrow and fall
           through to a regular r44 with a fresh 0x81. */
        K f=0;
        if(0x40==s(f_raw) && 4==T(f_raw)) {
          char *skf=sk(f_raw);
          if(skf[0]) {
            f=scope_get(cs,f_raw);
            if(f && E(f)) { for(int j=0;j<N;j++) _k(pxk[j]); n(xx)=0; --paramsi; *pA++=f; _k(f_raw); break; } /* free reduced args before bailing on an undefined head */
          }
        }
        else if(0xc3==s(f_raw) || 0xd9==s(f_raw) || 0xda==s(f_raw)) {
          /* 0xc4 retired in Pass 4 */
          f=k_(f_raw);
        }
        if(f && (0xc3==s(f) || 0xd9==s(f) || 0xda==s(f))) {
          if(0xc3==s(f)) {
            K *pf=px(f);
            if(6!=T(pf[2]) && (u64)FN_VALENCE(pf[3])==(u64)N) {
              int has_inull=0;
              for(int j=0;j<N;j++) if(pxk[j]==inull) { has_inull=1; break; }
              if(!has_inull) {
                K args_borrow=k_(xx);
                K r=fne_fast(f,args_borrow);
                _k(f_raw);
                /* args_borrow refcount goes from 2 to 1 inside fne_fast
                   (it _k's x but skips _k(pd[1]) since ps[5]=1). xx
                   stays alive in the pool, but its entries still hold
                   our +1 refs from reduce() -- release them now or
                   they leak. Inline the heap-K branch of _k to skip
                   the call overhead for inline atoms; kh() is the
                   heap test (a hand-written type list here missed
                   boxed longs and leaked one ref per call). */
                for(int j=0;j<N;j++) {
                  K a=pxk[j];
                  if(!E(a) && kh(a)) {
                    ko *kk=(ko*)(b(48)&a);
                    if(kk->r>0) --kk->r;
                    else _k(a);
                  }
                }
                n(xx)=0;          /* return params[] entry to pool */
                --paramsi;
                *pA++=r;
                break;
              }
            }
          }
          /* projection / 0xda wrapped / non-fne_fast lambda: build a
             fresh 0x81 from the borrowed buffer (so r44/fne can take
             ownership) and dispatch through fapply (handles 0xda peel). */
          K xs=tn(0,N); K *pxs=px(xs);
          for(int j=0;j<N;j++) pxs[j]=k_(pxk[j]);
          K args=st(0x81,xs);
          for(int j=0;j<N;j++) _k(pxk[j]);
          n(xx)=0;
          --paramsi;
          K r=fapply(f,args,0);
          _k(f_raw);
          *pA++=r;
          break;
        }

        /* Generic fallback: build a 0x44 and let r44 dispatch. */
        if(f) _k(f);
        K xs=tn(0,N); K *pxs=px(xs);
        for(int j=0;j<N;j++) pxs[j]=k_(pxk[j]);
        K args_plist=st(0x81,xs);
        for(int j=0;j<N;j++) _k(pxk[j]);
        n(xx)=0;
        --paramsi;
        {
          K w=tn(0,2); K *pw=px(w);
          pw[0]=f_raw;
          pw[1]=args_plist;
          *pA++=r44(st(0x44,w));
        }
        break;

apply_n_fallback: {
        /* Old path: build the 0x44 from heap buffers. */
        K xs=tn(0,N); K *pxs=px(xs);
        K err2=0;
        for(int j=0;j<N;j++) {
          K a=pA[1+j];
          if(s(a)) a=reduce(a);
          if(a && E(a)) {  /* errors have s==0; check unconditionally */
            err2=a;
            for(int k=j+1;k<N;k++) _k(pA[1+k]);
            n(xs)=j;
            _k(xs);
            _k(f_raw);
            break;
          }
          pxs[j]=a;
        }
        if(err2) { *pA++=err2; break; }
        K args_plist=st(0x81,xs);
        K w=tn(0,2); K *pw=px(w);
        pw[0]=f_raw;
        pw[1]=args_plist;
        *pA++=r44(st(0x44,w));
        break;
        }
      } break;
      default: k_(v);
      }
      break;
    case 1: /* 32 33 34 ... */
      if(pA<=A) {*pA++=v; break; }
      a=*--pA;
      if(!a) { *pA++=KERR_TYPE; break; }
      if(0x42==s(a)) { a=r42(a); if(E(a)||EXIT) { *pA++=a; break; } }
      /* Except for cond, $[c;t;f].  A one- or two-slot $[..] is never a
         cond (r44 keeps that n>2 test): it is an ordinary bracket call of
         the format verb, and must build the same 0x44 node every other verb
         gets, so that a hole projects ($[x;] is $[x;], as #[x;] is) instead
         of reaching k() with a bare hole as its argument (a type error). */
      if((0x41==s(a)||0x81==s(a))&&(c%32!=19||n(a)<=2)) {
        K jn=tn(0,2); K *pjn=px(jn);
        pjn[0]=v;
        pjn[1]=a;
        *pA++=st(0x44,jn);
        break;
      }
      if(0x44==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f[i]:+ */
        ++i;
        *pA++=assign44(a,k_(v),&quiet);
      }
      else if(0x40==s(a)&&i+1<nx&&64==ik(px[i+1])&&(pA==A||all_assign_targets_(px,nx,i+2,A,pA))) { /* f:+ */
        ++i;
        p=scope_set(cs,a,k_(v));  /* add ref since v is borrowed from parse tree */
        if(E(p)) { _k(a); *pA++=p; }
        else { *pA++=p; quiet=1; }
      }
      else {
        if(s(a)) {
          if(0x40==s(a)) { a=r40(a); if(E(a)||EXIT) { *pA++=a; break; } }
          if(0x44==s(a)) { a=r44(a); if(E(a)||EXIT) { *pA++=a; break; } }
          if(0xc5==s(a)) { a=rc5(a); if(E(a)||EXIT) { *pA++=a; break; } }
          if(0xd0==s(a)) { a=rd0(a); if(E(a)||EXIT) { *pA++=a; break; } }
        }
        if(c==32) { /* return */
          /* :x must END the statement.  A verb still pending after it
             (`- : 5`, `-':1 3 6`, `zzz':x`) would be silently swallowed
             by the early return -- those spellings are digraph
             leftovers, removed in gk; reject instead of discarding the verb. */
          K ii=i+1;
          while(ii<nx && 0x83==s(px[ii])) ++ii;
          if(ii<nx) { _k(a); *pA++=KERR_TYPE; break; }
          *pA++=a; RETURN=1; break;
        }
        else if(19==c%32&&(0x41==s(a)||0x81==s(a))&&n(a)>2) { *pA++=cond_(a); _k(a); }
        else if(0x41==s(a)||0x81==s(a)) {
          if(0x41==s(a)) { a=rl(a,0x81); if(E(a)||EXIT) { *pA++=a; break; } }
          pa=px(a);
          if(na==1) *pA++=kq(c%32,0,k_(pa[0]));
          else if(na==2) *pA++=kq(c%32,k_(pa[0]),k_(pa[1]));
          else if(na==3&&c%32==13) *pA++=loud(kamendi3(k_(pa[0]),k_(pa[1]),k_(pa[2])));
          else if(na==4&&c%32==13) *pA++=loud(kamendi4(k_(pa[0]),k_(pa[1]),k_(pa[2]),k_(pa[3])));
          else if(na==3&&c%32==11) *pA++=loud(kamend3(k_(pa[0]),k_(pa[1]),k_(pa[2])));
          else if(na==4&&c%32==11) *pA++=loud(kamend4(k_(pa[0]),k_(pa[1]),k_(pa[2]),k_(pa[3])));
          else *pA++=KERR_VALENCE; /* valence */
          _k(a);
        }
        else if(!VST(a)) { _k(a); *pA++=KERR_TYPE; }
        else if(composition_value(a)) {
          /* A primitive verb JUXTAPOSED with a function value (fixed dyad /
             projection / composition / derived verb: 0xd0/0xd9/0xc5/0xda)
             COMPOSES (prepends) instead of executing.  A LAMBDA projection
             is a noun and falls through.
             Keep this ahead of monadic fusion lookahead: a kernel may decline
             a train, but the generic monad fallback would execute it rather
             than preserving composition. */
          K cvl=tn(0,2); K *pcvl=px(cvl);
          pcvl[0]=t(1,st(0xc0,(c%32)+32)); /* the primitive as a 0xc0 verb atom */
          pcvl[1]=a;                       /* the train (ownership transfers) */
          K cq=tn(0,2); K *pcq=px(cq); pcq[0]=cvl; pcq[1]=tn(3,0);
          *pA++=st(0xc5,cq);
        }
        else if(c%32==6 && i+1<nx
                && fusion_prim_token_(px[i+1],3)) {
          /* *|a: return a's final item without allocating/reversing a. */
          *pA++=loud(last_(a)); _k(a); ++i;
        }
        else if((c%32==7||c%32==8) && i+1<nx) {
          int down=c%32==8;
          K fr=0;
          /* a@<a / a@>a: both source occurrences resolve to the same
             underlying value.  Requiring identity avoids changing the more
             general y@<x evaluation order while covering the sort idiom. */
          if(fusion_dyad_token_(px[i+1],13) && pA>A
             && left_arg_available_(&pA[-1],1,0)) {
            K y=fusion_payload_(pA[-1]);
            if(y && !E(y) && !EXIT && y==a && sortvalues(a,down,&fr)) {
              _k(y); _k(*--pA); _k(a); *pA++=fr; ++i; break;
            }
            if(y && !E(y)) _k(y);
          }
          /* k#<a and y@k#<a (and descending variants).  The take count is
             already parked below a in RPN; only nonnegative k<=#a is fused,
             leaving cycling/negative/sentinel behavior to ordinary take. */
          if(fusion_dyad_token_(px[i+1],15) && pA>A
             && left_arg_available_(&pA[-1],1,0)) {
            K take=fusion_payload_(pA[-1]);
            if(take && !E(take) && !EXIT) {
              if(i+2<nx && fusion_dyad_token_(px[i+2],13) && pA>A+1
                 && left_arg_available_(&pA[-2],1,0)) {
                K y=fusion_payload_(pA[-2]);
                if(y && !E(y) && !EXIT
                   && topgradeat(y,a,take,down,&fr)) {
                  _k(y); _k(take); _k(*--pA); _k(*--pA); _k(a);
                  *pA++=fr; i+=2; break;
                }
                if(y && !E(y)) _k(y);
              }
              if(topgrade(a,take,down,&fr)) {
                _k(take); _k(*--pA); _k(a); *pA++=fr; ++i; break;
              }
              _k(take);
            }
          }
          *pA++=kq(c%32,0,a);
        }
        else if(c%32==9 && i+1<nx
                && fusion_modified_prim_(px[i+1],15,'\'')) {
          K fr;
          if(groupcounts(a,&fr)) {
            _k(a); *pA++=fr; ++i; break;
          }
          *pA++=kq(c%32,0,a);
        }
        else *pA++=kq(c%32,0,a);
      }
      break;
    case 2: /* 64 64 66 ... */
      /* an assign token with no target/value to consume is a malformed statement */
      if(pA<=A+1) { *pA++=KERR_PARSE; break; }
      b=*--pA;
      a=*--pA;

      if(!a||!b) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
      if(0x42==s(b)) { b=r42(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
      /* Operands are evaluated right to left.  A parenthesised left operand
         used to be reduced here, ahead of a right operand that was still an
         unreduced name or f[..] token, so (p 1)*p[2] ran p 1 first while
         (p 1)*p[x] ran it second.  For an ordinary dyad it now waits until
         the right operand is fully reduced below.  Assignment keeps the old
         order: its left side is a target, not a value. */
      int alate=c!=64&&0x42==s(a);
      if(0x42==s(a)&&!alate) { a=r42(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
      if(0x41==s(b)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
      if(c==64) {
        if(0x40==s(a)) { /* a:1 - always local */
          if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
          if(!VST(b)) { _k(b); *pA++=KERR_PARSE; break; }
          p=scope_set(cs,a,b);
          if(E(p)) { _k(a); *pA++=p; }  /* b already freed by scope_set */
          else { *pA++=p; quiet=1; }
        }
        else if(0x44==s(a)) {
          /* reduce any subtyped RHS, as the 0x40-target branch above does:
             literal spellings like c[0]:(2+), or c[0]:+[;2], arrive as
             0xd0/0x44/0xc5 and must collapse to the same value a name would */
          if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
          pa=px(a);
          //if(0x41!=s(pa[1])) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
          if(0x41==s(pa[1])) { p=r41(k_(pa[1])); if(E(p)||EXIT) { _k(a); _k(b); *pA++=p; break; } }
          else if(0x81==s(pa[1])) p=k_(pa[1]);
          else { _k(a); _k(b); *pA++=KERR_TYPE; break; }
          K *pp=px(p);
          u64 zi=i+1; while(zi<nx && 0x83==s(px[zi])) ++zi;  /* trailing markers, as in return */
          int dsc=disc&&zi>=nx;  /* final token of a discarded statement */
          if(n(p)==1) *pA++=assign(k_(pa[0]),k_(pp[0]),b,dsc);
          else if(n(p)) *pA++=assign(k_(pa[0]),k_(p),b,dsc);
          else *pA++=assign(k_(pa[0]),null,b,dsc);
          if(!E(pA[-1])) quiet=1;
          _k(a); _k(p);
        }
        else if(0x40!=s(a)) { _k(a); _k(b); *pA++=KERR_TYPE; } /* 1:1 (type) */
      }
      else {
        if(0x43==s(a)||0x43==s(b)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        if(0x41==s(a)||0x41==s(b)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
        if(alate) { /* the parenthesised left operand, after the right one */
          a=r42(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; }
          if(0x43==s(a)||0x41==s(a)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        }
        if(s(a)) { a=reduce(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
        w=c%32;
        /* A function value on the left is still a noun for ordinary dyads:
           `(2+),3` joins the function and 3.  Only . and @ explicitly apply
           that value (`(2+)@3`), matching names and other function subtypes.  The
           old subtype-only shortcut fired for every dyad and silently turned
           comma/plus/etc. into function application.
           @ hands b over as the one argument.  . is left to dot below, where b
           is the argument LIST as it is for any other function: this shortcut
           used to take . as well, so (1,) . () was 1,() and (1,) . 2 3 was
           1 2 3 where (1,)[] is (1;) and .[1,;2 3] a valence error (t842). */
        if(w==13 && 0xd0==s(a) && 0xd0!=s(b)) *pA++=fep(a,0,b,0);
        else if(w==13 && 0xd7==s(a)) *pA++=fep(a,0,b,0);
        else {
          if((w==11||w==13)&&0x04==T(a)&&!s(a)) { /* `a . 0; `a @ 0 */
            a=vlookup(a);
            if(KERR_VALUE==a) a=null;
            else if(E(a)||EXIT) { _k(b); *pA++=a; break; }
          }
          if(w==11 && (0xcc==s(a)||0xcd==s(a))) {
            if(!s(b) && T(b)==0) b=st(0x81,b);
            *pA++=fep(a,0,b,0);
            break;
          }
          if(!VST(a)||!VST(b)) { _k(b); _k(a); *pA++=KERR_TYPE; break; }
          /* +\\0j+x: collapse sentinel-aware int-to-long widening with its
             immediately following sum scan.  The analogous fold loses to the
             generic SIMD-friendly widen-then-sum pipeline, so leave it alone. */
          if(w==1 && i+1<nx
             && fusion_modified_prim_(px[i+1],1,'\\')) {
            K wx=0,wr;
            if(T(a)==8 && !jk(a) && T(b)==-1 && !s(b)) wx=b;
            else if(T(b)==8 && !jk(b) && T(a)==-1 && !s(a)) wx=a;
            if(wx && widenintscan(wx,&wr)) {
              _k(a); _k(b); *pA++=wr; ++i; break;
            }
          }
          /* Comparison consumers are adjacent in emitted RPN, so collapse
             the longest applicable sequence before materialising its 0/1
             vector.  A literal monadic ~ is kept as an inversion flag (not
             rewritten to an opposite comparator: NaN semantics differ).
             Every kernel borrows inputs and declines on unsupported shapes;
             the generic evaluator below then retains exact errors/semantics. */
          if(w==7||w==8||w==9) {
            u64 u=i+1;
            i8 inv=0,op=(i8)(w==7?-1:w==8?1:0);
            K wr=0;
            if(u<nx && fusion_prim_token_(px[u],10)) { inv=1; ++u; }

            if(u<nx && fusion_prim_token_(px[u],5)) { /* & comparison */
              /* F/y@&comparison: filtered numeric fold. */
              if(u+2<nx && fusion_dyad_token_(px[u+1],13)
                 && (fusion_modified_prim_(px[u+2],1,'/')
                     ||fusion_modified_prim_(px[u+2],5,'/')
                     ||fusion_modified_prim_(px[u+2],6,'/'))
                 && pA>A && left_arg_available_(&pA[-1],1,0)) {
                K y=fusion_payload_(pA[-1]);
                if(y && !E(y) && !EXIT
                   && filterredcmp(y,a,b,op,inv,
                        fusion_modified_prim_(px[u+2],1,'/')?1:
                        fusion_modified_prim_(px[u+2],5,'/')?5:6,&wr)) {
                  _k(y); _k(*--pA); _k(a); _k(b); *pA++=wr;
                  i=u+2; break;
                }
                if(y && !E(y)) _k(y);
              }
              /* y@&comparison: copy selected payload values directly. */
              if(u+1<nx && fusion_dyad_token_(px[u+1],13)
                 && pA>A && left_arg_available_(&pA[-1],1,0)) {
                K y=fusion_payload_(pA[-1]);
                if(y && !E(y) && !EXIT && filtercmp(y,a,b,op,inv,&wr)) {
                  _k(y); _k(*--pA); _k(a); _k(b); *pA++=wr;
                  i=u+1; break;
                }
                if(y && !E(y)) _k(y);
              }
              /* #&comparison and *&comparison. */
              if(u+1<nx && (fusion_prim_token_(px[u+1],15)
                             ||fusion_prim_token_(px[u+1],3))) {
                i8 mode=fusion_prim_token_(px[u+1],15)
                          ?CMP_COUNT_WHERE:CMP_FIRST_WHERE;
                if(cmpterminal(a,b,op,inv,mode,&wr)) {
                  _k(a); _k(b); *pA++=wr; i=u+1; break;
                }
              }
              /* Bare &comparison, including &~comparison.  Do not capture an
                 adverbed &: its valence/derived-function behavior is distinct. */
              if((u+1>=nx || 0x85!=s(px[u+1]))
                 && wherecmp(a,b,op,inv,&wr)) {
                _k(a); _k(b); *pA++=wr; i=u; break;
              }
            }
            /* +/comparison, &/comparison, |/comparison. */
            if(u<nx && (fusion_modified_prim_(px[u],1,'/')
                         ||fusion_modified_prim_(px[u],5,'/')
                         ||fusion_modified_prim_(px[u],6,'/'))) {
              i8 mode=fusion_modified_prim_(px[u],1,'/')?CMP_SUM_BOOL:
                      fusion_modified_prim_(px[u],5,'/')?CMP_ALL_BOOL:CMP_ANY_BOOL;
              if(cmpterminal(a,b,op,inv,mode,&wr)) {
                _k(a); _k(b); *pA++=wr; i=u; break;
              }
            }
          }
          *pA++=kq(w,a,b);
        }
      }
      break;
    case 7: /* juxtaposition */
      if(pA<=A+1) break;
      b=*--pA;
      a=*--pA;
      if(!a||!b) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
      if(0x42==s(b)) { b=r42(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
      /* Right to left, as in case 2: a parenthesised left item waits for a
         right item that is still unreduced, (p 1 2 3) p[0].  Only when the
         right item goes straight to the plain reduce(b) below -- an adverb,
         an argument list or a modified verb on the right is one of the
         special shapes in between, which want the left item reduced now. */
      int jlate=0x42==s(a)&&s(b)&&0xda!=s(b)&&0x85!=s(b)&&0x41!=s(b)&&0x81!=s(b);
      if(0x42==s(a)&&!jlate) { a=r42(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }

      /* `outer g'[args]`: some right-leaning parse shapes emit the JUXT
         between outer and the already-wrapped g' BEFORE the bracket token.
         Do not apply outer to the modified FUNCTION value.  Compose the two
         callables now; the pending bracket then applies that composition, so
         the result is outer(g'[args]).  A noun in the same position remains
         the genuine left argument of dyadic each. */
      if(i+1<nx && (0x41==s(px[i+1])||0x81==s(px[i+1])) && 0xda==s(b)) {
        if(0x40==s(a)||0x44==s(a)) a=reduce(a);
        if(E(a)||EXIT) { _k(b); *pA++=a; break; }
        if(s(a) && ISF(a)) {
          K cvl=tn(0,2); K *pcvl=px(cvl); pcvl[0]=a; pcvl[1]=b;
          K cq=tn(0,2); K *pcq=px(cq); pcq[0]=cvl; pcq[1]=tn(3,0);
          *pA++=st(0xc5,cq);
          break;
        }
      }
      char avb[256],*av=avb;
      *av=0;

      /* Issue #2 Pass 6: postfix adverb wrap. The parser's postfix-
         restructure left-folds adverb chains so a naked 0x85 always
         lands as `b` immediately after its target value. Reduce a if
         needed (0x44/0xd0/name), then wrap into 0xda(a, av) -- or
         extend an existing 0xda's av string -- so subsequent
         juxtaposition steps see a proper adverbed K.  A composition is
         wrapped like any other value, written out or through a name:
         (floor sqrt)/ and c/ are the same 0xda(c,"/").  The written-out one
         used to put the adverb in the composition's own slot instead, which
         nothing reads when the value is applied: h:(floor sqrt)/ gave h 16.0
         as 4.0, one application, where (floor sqrt)/16.0 converges to 1.0
         (t845). */
      if(0x85==s(b) && a && 0x85!=s(a) && 0x41!=s(a) && 0x81!=s(a)
         && 0x43!=s(a) && 0x45!=s(a)) {
        char *bav=(T(b)==-3)?(char*)px(b):"";
        if(0x40==s(a)) {
          /* resolve name -- post-pass-6 names never carry adverbs */
          a=vlookup(a);
          if(E(a)) { _k(b); *pA++=a; break; }
        }
        if(0xc9==s(a)||0xca==s(a)||0xcb==s(a)) {
          K a2=rpd(a); _k(a); a=a2;
          if(E(a)||EXIT) { _k(b); *pA++=a; break; }
        }
        if(0x44==s(a)) { a=r44(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
        if(0xc5==s(a)) { a=rc5(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
        if(0xd0==s(a)) { a=rd0(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
        if(!VST(a)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        if(0xda==s(a)) {
          /* extend the existing 0xda's av string in-place */
          K *pa=px(a);
          K oldav=pa[1];
          char *pav=(T(oldav)==-3)?(char*)px(oldav):"";
          int la=strlen(pav), lb=strlen(bav);
          if(la+lb>=256) { _k(a); _k(b); *pA++=KERR_LENGTH; break; }
          char av2[256];
          memcpy(av2,pav,la);
          memcpy(av2+la,bav,lb+1);
          K newav=tnv(3,la+lb,xmemdup(av2,la+lb+1));
          _k(oldav);
          pa[1]=newav;
          _k(b);
          *pA++=a;
        }
        else {
          a=vcap(a); if(E(a)) { _k(b); *pA++=a; break; } /* copy noun operand to avoid a self-referential 0xda cycle */
          int lb=strlen(bav);
          K newav=tnv(3,lb,xmemdup(bav,lb+1));
          K w=tn(0,2); K *pw=px(w);
          pw[0]=a;
          pw[1]=newav;
          _k(b);
          *pA++=st(0xda,w);
        }
        break;
      }

      if(0x41==s(b)||0x81==s(b)) {
        if(0x85==s(a)) { t=tn(0,3); pt=px(t); pt[1]=a; pt[2]=b; *pA++=st(0x45,t); }
        else { K jn=tn(0,2); K *pjn=px(jn); pjn[0]=a; pjn[1]=b; *pA++=st(0x44,jn); }
        break;
      }

      if(s(b)) { b=reduce(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
      if(jlate) { a=r42(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
      /* Issue #2 Pass 6: names never carry adverbs.  Just resolve. */
      if(0x40==s(a)) {
        a=vlookup(a);
        if(E(a)) { _k(b); *pA++=a; break; }
      }
      if(!*av) av=0;
      if(s(a)) {
        if(0x44==s(a)) { a=r44(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
        if(0xd0==s(a)) { a=rd0(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
        if(0xc5==s(a)) { a=rc5(a); if(E(a)||EXIT) { _k(b); *pA++=a; break; } }
        /* a predefined fn held as a VALUE (via .r or a dict) juxtaposed with
           its argument: resolve like rpd does for the lexer-emitted token */
        if(0xc9==s(a)||0xca==s(a)||0xcb==s(a)) {
          K a2=rpd(a); _k(a); a=a2;
          if(E(a)||EXIT) { _k(b); *pA++=a; break; }
        }
        if(!VST(a)) { _k(b); _k(a); *pA++=KERR_TYPE; break; }
      }

      /* Issue #2 Pass 6: 0xda(0xc6,av) -- post-pass-6 the lexer no longer
         slurps adverbs onto sin/abs/etc., so the (sin,"/") pair lands
         here as 0xda after case 7's postfix-wrap (replaces the old
         0xc6==s(b) + stripav path that pulled adverbs out of the name).
         At this point a is the seed (e.g. 5 in `5 sin/2` or `f:5 sin/`)
         and the assign target `f` is one slot below on the stack. */
      if(0xda==s(b)) {
        K *pwb=px(b); K wfb=pwb[0]; K wavb=pwb[1];
        char *pavb_str=(T(wavb)==-3 && n(wavb)>0)?(char*)px(wavb):"";
        if(0xc6==s(wfb) && a
           && (!strcmp(pavb_str,"/")||!strcmp(pavb_str,"\\"))
           && i+1<nx && 0xc0==s(px[i+1]) && ik(px[i+1])==64
           && pA>A) {
          /* f:5 sin/ -- assign 0xd0(seed, 0xda(sin,av)) to name f.
             The 0xd0 second slot holds the adverbed verb; rd0/fe
             understand 0xda(0xc6,av) via the case 0xda blocks. */
          K target=*--pA;
          if(0x40!=s(target)&&0x44!=s(target)) { _k(target); _k(a); _k(b); *pA++=KERR_TYPE; break; }
          ++i;
          K d0=tn(0,2); K *pd0=px(d0);
          pd0[0]=a; pd0[1]=b;  /* b is the 0xda(sin,av) wrapper; transfer ownership */
          if(0x44==s(target)) { *pA++=assign44(target,st(0xd0,d0),&quiet); break; } /* f[i]:5 sin/ */
          p=scope_set(cs,target,st(0xd0,d0));
          if(E(p)) { *pA++=p; }
          else { *pA++=p; quiet=1; }
          break;
        }
      }

      /* Issue #2 Pass 3b-5: 0xd9 with av set must follow c3_apply
         dispatch (for n f/x primitive do, etc.). Bare 0xd9 (no av)
         keeps simple fe path below. */
      if(0xd9==s(a) && av && *av) goto c3_apply;
      switch(s(a)) {
      case 0xc3: /* 0xc4 retired in Pass 4 */
c3_apply:
        /* 0xd9 also lands here via `goto c3_apply` from the 0xda
           wrapper case below when an adverb is involved (val-1/2
           projection scan/over with optional left seed). Bare
           0xd9 juxtaposition (no adverb) goes through the simple
           fe-based case below. */
        if(0x81==s(b)) { *pA++=fnep(a,b,av); } /* f[x] */
        else if(ISF(b)&&0xc3!=s(b)&&0xd9!=s(b)&&0xda!=s(b)&&(!av||!*av)) {  /* {x} val */
          /* Pass 2b-step-4 / Pass 4: exclude 0xda(c3,...) and 0xd9
             projection from compose -- they belong in the lambda-
             RHS branch below (0xd7 wrap).  0xc4 retired. */
          p=tn(0,2); pp=px(p);
          pp[0]=a; pp[1]=b;
          K q=tn(0,2); K *pq=px(q);
          pq[0]=p;
          pq[1]=tn(3,0); /* adverbs */
          *pA++=st(0xc5,q);
        }
        else if(0x45==s(b)) {
          pb=px(b);
          K b1=k_(pb[1]);
          K b2=k_(pb[2]);
          char *pb1=px(b1);
          /* Issue #2 Pass 6: combine peeled outer av (from a 0xda peel)
             with the 0x45's own av so f={,x}' followed by ' yields
             "''" (each-of-each), not just "'". */
          char comb[256];
          {
            int la=(av&&*av)?strlen(av):0;
            int lb=strlen(pb1);
            if(la+lb>=256) { _k(b1); _k(b2); _k(a); _k(b); *pA++=KERR_LENGTH; break; }
            if(la) memcpy(comb,av,la);
            memcpy(comb+la,pb1,lb+1);
          }
          char *cav=comb;
          if(0x44==s(b2)) { b2=r44(b2); if(E(b2)||EXIT) { _k(b1); _k(a); _k(b); *pA++=b2; break; } }
          if(0x41==s(b2)) { b2=r41(b2); if(E(b2)||EXIT) { _k(b1); _k(a); _k(b); *pA++=b2; break; } }
          if(0x81==s(b2)) *pA++=fnep(a,b2,cav);
          else {
            if(!VST(b2)) { _k(b1); _k(b2); _k(a); _k(b); *pA++=KERR_TYPE; break; }
            /* Issue #2 Pass 6: dyadic-juxt detection.  When the next
               token is JUXT (0xff) and there's a left-seed on the
               stack, treat as dyadic each: 1 g'!5 -> 1 2 3 4 5.
               Mirrors the analogous detection in case 0xda.
               A bare adverb below (0x85, or an 0x45/0x43 adverb node)
               is not a seed -- it's a pending head's adverb (f'g'x):
               decline, apply monadically, and let the remaining JUXTs
               attach the head, so f'g'x == f'(g'x). */
            int cerr=0,ctl=0;
            if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff)
              ctl=ctl_through_adverbs_(&pA[-1],1==ik(val(a)),cav,
                    i+1<nx && all_assign_targets_(px,nx,i+1,A,pA),&cerr);
            if(cerr) { ++i; _k(a); _k(b); _k(b1); _k(b2); break; }
            if(strlen(cav) && pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff
               && left_arg_available_(&pA[-1],
                    ctl || ik(val(a))==2 || (ik(val(a))==1 && av_ends_overscan_(cav)),
                    i+1<nx && all_assign_targets_(px,nx,i+1,A,pA))) {
              ++i;
              t=*--pA;
              if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); _k(b1); _k(b2); *pA++=t; break; } }
              if(!VST(t)) { _k(a); _k(b); _k(b1); _k(b2); _k(t); *pA++=KERR_TYPE; break; }
              /* Issue #2 Pass 6: primitive do/while.  When the lambda
                 is monadic (val=1) and av is "/" or "\\", `n f/ x`
                 means do-n-times (atom int) or do-while (monadic
                 function).  Mirrors the dispatch in case 0xda below. */
              if(0xc3==s(a) && ik(val(a))==1
                 && (!strcmp(cav,"/")||!strcmp(cav,"\\"))) {
                K f=kcp(a);
                if(E(f)) { _k(a); _k(b); _k(b1); _k(b2); _k(t); *pA++=f; break; }
                if(s(t)==0 && (T(t)==1||T(t)==8) && !strcmp(cav,"/")) { *pA++=overmonadnp(f,t,b2,""); quiet=0; }
                else if(ISF(t) && ik(val(t))==1 && !strcmp(cav,"/")) { *pA++=overmonadbp(f,t,b2,""); quiet=0; }
                else if(s(t)==0 && (T(t)==1||T(t)==8) && !strcmp(cav,"\\")) { *pA++=scanmonadnp(f,t,b2,""); quiet=0; }
                else if(ISF(t) && ik(val(t))==1 && !strcmp(cav,"\\")) { *pA++=scanmonadbp(f,t,b2,""); quiet=0; }
                else { _k(f); _k(t); _k(b2); *pA++=KERR_TYPE; }
                _k(a); _k(b); _k(b1);
                break;
              }
              *pA++=avdop(a,t,b2,cav);
            }
            else if(strlen(cav)) *pA++=avdop(a,0,b2,cav);
            else {
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=b2; n(xx)=1;
              *pA++=fnep(a,k_(xx),0);
              _k(b2); --paramsi;
            }
          }
          _k(b1); _k(b);
        }
        else if(0xc3==s(b)||0xda==s(b)) {
          /* Pass 2b-step-4 / Pass 4: 0xda(c3,av) RHS -- read av
             from wrapper instead of inner pf[3]. Used by 0xd7
             (over/scan-with-seed) and similar constructions.
             0xc4 retired. */
          K *pb=px(b);
          K fav=0;
          if(0xc3==s(b)) fav=0;
          else /* 0xda */ fav=pb[1];
          char *favp=-3==T(fav)?(char*)px(fav):"";
          if((!strcmp(favp,"/") || !strcmp(favp,"\\"))) {
            a=vcap(a); if(E(a)) { _k(b); *pA++=a; break; } /* copy noun seed to avoid a self-referential 0xd7 cycle */
            t=tn(0,2); pt=px(t);
            pt[0]=a; pt[1]=b;
            *pA++=st(0xd7,t);
          }
          else if(0x45==s(b)) {
            pb=px(b);
            K b1=pb[1];
            K b2=pb[2];
            char *pb1=px(b1);
            if(0x81==s(b2)) { *pA++=fnep(a,k_(b2),pb1); _k(b); }
            else {
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=b2; n(xx)=1;
              *pA++=fnep(a,k_(xx),pb1);
              --paramsi;
              _k(b);
            }
          }
          else {
            xx=params[paramsi++]; pxk=px(xx); pxk[0]=b; n(xx)=1;
            *pA++=fnep(a,k_(xx),av);
            _k(b); --paramsi;
          }
        }
        /* Also reached by `goto c3_apply` after a generic 0xda wrapper is
           peeled to a file verb; it is not limited to switch case 0xc3. */
        else if(0xcc==s(a)||0xcd==s(a)) {
          if(0x44==s(b)) b=r44(b);
          if(E(b)||EXIT) { _k(a); *pA++=b; break; }
          if(0x45==s(b)) {
            pb=px(b);
            mv=px(pb[1]);
            if(s(pb[2])) { p=reduce(k_(pb[2])); if(E(p)||EXIT) { _k(a); _k(b); *pA++=p; break; } }
            else p=k_(pb[2]);
            if(!VST(p)) { _k(a); _k(b); _k(p); *pA++=KERR_TYPE; break; }
            *pA++=fep(a,0,p,mv);
            _k(b);
          }
          else if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff
                  &&left_arg_available_(&pA[-1],1,0)) {
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
            *pA++=fep(a,t,b,av);
          }
          else *pA++=fep(a,0,b,av);
        }
        else {
          if(0x44==s(b)) b=r44(b);
          if(E(b)||EXIT) { _k(a); *pA++=b; break; }
          if(0x43==s(b)) { _k(a); _k(b); *pA++=KERR_PARSE; break; }  /* TODO */
          valence=val(a);
          if(valence==0||valence==1) { /* f x */
            K fav=0;
            /* Issue #2 Pass 6: bare 0xc3 has no av slot; 0xd9 wraps
               leave av (if any) on the outer 0xda wrapper. */
            if(0xc3==s(a) || 0xd9==s(a) || 0xd0==s(a)) fav=0; /* 0xd0: h:(1+)'; h 1 2 3 */
            else { _k(a); _k(b); *pA++=KERR_PARSE; break; } /* 0xc4 retired */
            char *favp=-3==T(fav)?(char*)px(fav):"";
            if(av && *av) favp=av;
            if(av_ends_overscan_(favp)
               &&pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff&&left_arg_available_(&pA[-1],1,0)) {  /* dyadic juxtaposition */
              /* primitive do/while */
              ++i;
              t=*--pA;
              if(0x43==s(b)) { *pA++=KERR_PARSE; _k(a); _k(b); break; } /* f[]'[] not handled here; push a real error, never a NULL operand (cf. sibling at ~1837) */
              if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
              if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
              K f=kcp(a); _k(a);
              if(E(f)) { _k(b); _k(t); *pA++=f; break; }
              if(s(t)==0 && (T(t)==1||T(t)==8) && !strcmp(favp,"/")) { *pA++=overmonadnp(f,t,b,""); quiet=0; }
              else if(ISF(t) && ik(val(t))==1 && !strcmp(favp,"/")) { *pA++=overmonadbp(f,t,b,""); quiet=0; }
              else if(s(t)==0 && (T(t)==1||T(t)==8) && !strcmp(favp,"\\")) { *pA++=scanmonadnp(f,t,b,""); quiet=0; }
              else if(ISF(t) && ik(val(t))==1 && !strcmp(favp,"\\")) { *pA++=scanmonadbp(f,t,b,""); quiet=0; }
              else { _k(f); _k(b); _k(t); *pA++=KERR_TYPE; break; }
            }
            else if(!strcmp(favp,"'")&&0==ik(val(a))) {
              K f=kcp(a);
              if(E(f)) { _k(a); _k(b); *pA++=f; break; }
              char av2[256];
              if(strlen(favp)+strlen(av?av:"")>255) { _k(f); _k(a); _k(b); *pA++=KERR_LENGTH; break; }
              memcpy(av2,favp,strlen(favp));
              memcpy(av2+strlen(favp),av?av:"",strlen(av?av:"")+1);
              *pA++=avdop(f,0,b,av2);
              _k(a);
            }
            else if(0x45==s(b)) {
              pb=px(b);
              K b1=pb[1];
              K b2=pb[2];
              char *pb1=px(b1);
              if(0x81==s(b2)) { *pA++=fnep(a,k_(b2),pb1); _k(b); }
              else {
                xx=params[paramsi++]; pxk=px(xx); pxk[0]=b2; n(xx)=1;
                *pA++=fnep(a,k_(xx),pb1);
                --paramsi;
                _k(b);
              }
            }
            else {
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=b; n(xx)=1;
              *pA++=fnep(a,k_(xx),av);
              _k(b); --paramsi;
            }
          }
          else if(valence==2) { /* a f x */
            if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff&&left_arg_available_(&pA[-1],1,0)) {  /* dyadic juxtaposition */
              ++i;
              t=*--pA;
              if(0x43==s(b)) { *pA++=KERR_PARSE; _k(a); _k(b); break; } /* f[]'[] not handled here; push a real error, never a NULL operand (cf. sibling at ~1837) */
              if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
              if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=t; pxk[1]=b; n(xx)=2;
              *pA++=fnep(a,k_(xx),av);
              _k(t); _k(b); --paramsi;
            }
            else if(0x43==s(b)) { *pA++=KERR_PARSE; _k(a); _k(b); break; } /* f[]'[] not handled here; push a real error, never a NULL operand (cf. sibling at ~1837) */
            else {
              xx=params[paramsi++]; pxk=px(xx); pxk[0]=b; n(xx)=1;
              *pA++=fnep(a,k_(xx),av);
              _k(b); --paramsi;
            }
          }
          else { *pA++=KERR_VALENCE; _k(a); _k(b); }
        }
        break;
      case 0xcc: case 0xcd: /* file verb held in a name/value */
        if(0x44==s(b)) b=r44(b);
        if(E(b)||EXIT) { _k(a); *pA++=b; break; }
        if(0x45==s(b)) {
          pb=px(b);
          mv=px(pb[1]);
          if(s(pb[2])) { p=reduce(k_(pb[2])); if(E(p)||EXIT) { _k(a); _k(b); *pA++=p; break; } }
          else p=k_(pb[2]);
          if(!VST(p)) { _k(a); _k(b); _k(p); *pA++=KERR_TYPE; break; }
          t=0;
          if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff
             &&left_arg_available_(&pA[-1],1,0)) {
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); _k(p); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(p); _k(t); *pA++=KERR_TYPE; break; }
          }
          if(!t && 0xcd==s(a)) a=set_sx(a,0xcc);
          *pA++=fep(a,t,p,mv);
          _k(b);
        }
        else if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff
                &&left_arg_available_(&pA[-1],1,0)) {
          ++i;
          t=*--pA;
          if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
          if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
          *pA++=fep(a,t,b,av);
        }
        else {
          if(0xcd==s(a)) a=set_sx(a,0xcc);
          *pA++=fep(a,0,b,av);
        }
        break;
      case 0xc0:
        w=ck(a)%32;
        if(0x81==s(b)) { /* f[1;2] */
          if(n(b)==2) { pb=px(b); *pA++=kq(w,k_(pb[0]),k_(pb[1])); }
          else *pA++=KERR_VALENCE;
          _k(b);
        }
        else if(0x45==s(b)) { // (,)'("012";"345";"678";"901")
          pb=px(b);
          mv=px(pb[1]);
          if(!VST(pb[2])) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
          if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff&&left_arg_available_(&pA[-1],1,0)) {  /* dyadic juxtaposition */
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
            pb=px(b);
            mv=px(pb[1]);
            *pA++=avdop(w,t,k_(pb[2]),mv);
          }
          else *pA++=avdop(w,0,k_(pb[2]),mv);
          _k(b);
        }
        else if(composition_value(b)) {
          /* compose a plain monadic verb with a projection/composition:
             `(# proj) x` == #(proj x).  See the sibling branch in case 0xda. */
          K cvl=tn(0,2); K *pcvl=px(cvl); pcvl[0]=k_(a); pcvl[1]=b;
          K cq=tn(0,2); K *pcq=px(cq); pcq[0]=cvl; pcq[1]=tn(3,0);
          *pA++=st(0xc5,cq);
        }
        else *pA++=kq(w,0,b);
        break;
      case 0: case 0x80:
        if(0x81==s(b)) {
          if(aa) { _k(a); _k(b); *pA++=KERR_RANK; break; } /* 0[] */
          if(n(b)==1) { pb=px(b); *pA++=kq(13,a,k_(pb[0])); /* a[b] */ }
          else if(n(b)==0) *pA++=kq(13,a,null); /* a[] */
          else *pA++=kq(11,a,k_(b(48)&b)); /* a[;1] */
          _k(b);
        }
        else if(0x43==s(b)) { /* a[]'x */
          pb=px(b);
          K b0=pb[0]; K b1=pb[1]; K b2=pb[2];
          if(0x41==s(b0)) { b0=r41(k_(b0)); if(E(b0)||EXIT) { *pA++=b0; _k(a); _k(b); break; } }
          else b0=k_(b0);
          K *pb0=px(b0);

          if(n(b0)==1) { t=kq(13,a,k_(pb0[0])); /* a[b] */ }
          else if(n(b0)==0) t=kq(13,a,null); /* a[] */
          else t=kq(11,a,k_(b(48)&b0)); /* a[;1] */

          if(E(t)||EXIT) *pA++=t;
          else if(0xc3==s(t) || 0xd9==s(t)) { /* 0xc4 retired */
            K xx;
            char *pb1=px(b1);
            if(0x81==s(b2)) *pA++=fnep(t,k_(b2),pb1);
            else {
              if(0x41==s(b2)) {
                b2=r41(k_(b2)); if(E(b2)||EXIT) { *pA++=b2; _k(t); _k(b); _k(b0); break; }
                *pA++=fnep(t,b2,pb1);
              }
              else if(0x44==s(b2)) {
                b2=r44(k_(b2)); if(E(b2)||EXIT) { _k(t); _k(b); _k(b0); *pA++=b2; break; }
                xx=params[paramsi++]; pxk=px(xx); pxk[0]=b2; n(xx)=1;
                *pA++=fnep(t,k_(xx),pb1);
                --paramsi;
              }
              else {
                xx=params[paramsi++]; pxk=px(xx); pxk[0]=b2; n(xx)=1;
                *pA++=fnep(t,k_(xx),pb1);
                --paramsi;
              }
            }
          }
          else {
            /* the selected item is a value, not a lambda: the adverb applies to it as to any
               value followed by `av args` -- a data value converges for / and \ and is a rank
               error otherwise (the 0x45 branch below), a callable goes through fe.  This used to
               drop t and push nothing, so `(#;,)[0]'(1 2;3 4 5)` and `(1 0 2)[]/0` were silently
               empty and a statement could evaluate to nothing (t809). */
            char *pb1=px(b1);
            if(s(b2)) { b2=reduce(k_(b2)); if(E(b2)||EXIT) { _k(t); _k(b); _k(b0); *pA++=b2; break; } }
            else b2=k_(b2);
            if(!s(t)||0x80==s(t)) {
              if(!strcmp(pb1,"/")) *pA++=loud(vnul(indexadv(t,b2,0)));
              else if(!strcmp(pb1,"\\")) *pA++=loud(vnul(indexadv(t,b2,1)));
              else { _k(t); _k(b2); *pA++=KERR_RANK; }
            }
            else *pA++=loud(vnul(fe(t,0,b2,pb1)));
          }
          _k(b);
          _k(b0);
        }
        else if(0x45==s(b)) {
          pb=px(b);
          K av1=pb[1]; char *pav1=av1?px(av1):"";
          if(s(pb[2])) { t=reduce(k_(pb[2])); if(E(t)) { _k(a); _k(b); *pA++=t; break; } _k(pb[2]); pb[2]=t; }
          if(pav1&&*pav1)  {
            /* n v/x, b v/x: an int count or a monadic predicate parked to the
               left makes it do or while, as for a monadic lambda.  Any other
               left value stays put and indexes the converge result (`l v/x`). */
            if((!strcmp(pav1,"/")||!strcmp(pav1,"\\"))&&0x81!=s(pb[2])
               &&pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff
               &&left_arg_available_(&pA[-1],1,i+1<nx&&all_assign_targets_(px,nx,i+1,A,pA))) {
              if(s(pA[-1])) {
                t=reduce(pA[-1]);
                pA[-1]=t;
                if(E(t)||EXIT) { ++i; _k(a); _k(b); break; }
              }
              if(indexctl(pA[-1])) {
                ++i;
                t=*--pA;
                *pA++=loud(vnul(indexdo(a,t,k_(pb[2]),'\\'==*pav1)));
                _k(b);
                break;
              }
            }
            if(!strcmp(pav1,"/")) *pA++=loud(vnul(indexadv(a,k_(pb[2]),0)));
            else if(!strcmp(pav1,"\\")) *pA++=loud(vnul(indexadv(a,k_(pb[2]),1)));
            else if(('/'==*pav1||'\\'==*pav1)&&0x81!=s(pb[2])) {
              /* v\'x: the first adverb makes the monad v\ and the rest run
                 over it, as they do when it is held ((v\')x, h:v\; h'x).
                 Written inline it was a rank error.  A count, a list of
                 counts or a test parked to the left goes along as the left
                 argument of those adverbs (2 v\'x is do 2 for each). */
              char c1[2]; c1[0]=*pav1; c1[1]=0;
              K w1=tn(0,2),*pw1=px(w1);
              pw1[0]=a; pw1[1]=tnv(3,1,xmemdup(c1,2));
              w1=st(0xda,w1);
              t=0;
              if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff
                 &&left_arg_available_(&pA[-1],1,i+1<nx&&all_assign_targets_(px,nx,i+1,A,pA))) {
                if(s(pA[-1])) {
                  t=reduce(pA[-1]);
                  pA[-1]=t;
                  if(E(t)||EXIT) { ++i; _k(w1); _k(b); break; }
                }
                t=pA[-1];
                if(indexctl(t)||(!s(t)&&(-1==T(t)||-8==T(t)||0==T(t)))) { ++i; --pA; }
                else t=0;
              }
              *pA++=avdop(w1,t,k_(pb[2]),pav1+1);
              _k(b);
              break;
            }
            else { _k(a); _k(b); *pA++=KERR_RANK; break; }
          }
          _k(b);
        }
        else if(0xc3==s(b)||0xda==s(b)) {
          /* Pass 2b-step-4 / Pass 4: 0xda(c3,av) RHS -- read av
             from wrapper.  0xc4 retired. */
          K *pb=px(b);
          K fav=0;
          if(0xc3==s(b)) fav=0;
          else /* 0xda */ fav=pb[1];
          char *favp=-3==T(fav)?(char*)px(fav):"";
          if((!strcmp(favp,"/") || !strcmp(favp,"\\"))) {
            a=vcap(a); if(E(a)) { _k(b); *pA++=a; break; } /* copy noun seed to avoid a self-referential 0xd7 cycle */
            t=tn(0,2); pt=px(t);
            pt[0]=a; pt[1]=b;
            *pA++=st(0xd7,t);
          }
          else if(0xda==s(b) && *favp) {
            /* seed juxtaposed with an each-adverbed verb -- `"."in'` = "." then
               0xda(in,"'") -- is a left-bound monadic projection {"." in' x}.
               Build a fixed-dyad 0xd0(seed, 0xda(verb,av)); fe() peels the 0xd0
               and applies the adverbed verb dyadically (seed as left arg).
               (`/`,`\` above take the 0xd7 seeded-fold channel instead; a bare
               each has no fold overload, so it's an ordinary projection.) */
            a=vcap(a); if(E(a)) { _k(b); *pA++=a; break; } /* copy noun seed to avoid a self-referential 0xd0 cycle */
            t=tn(0,2); pt=px(t);
            pt[0]=a; pt[1]=b; /* b is the 0xda(verb,av) wrapper; transfer ownership */
            *pA++=st(0xd0,t);
          }
          else if(0xc3==s(b)&&0x04==T(a)&&(!av||!*av)) {
            /* `f {..}: a symbol handle takes a lambda as its argument the way
               it takes any other value (`f 3, `f[{..}], `f@{..}), by the same
               steps as the `a 0 case below.  Only a noun on the left is the
               type error (t836). */
            a=r40(a);
            if(KERR_VALUE==a) a=null;
            else if(E(a)||EXIT) { _k(b); *pA++=a; break; }
            *pA++=kq(13,a,b);
          }
          else { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        }
        else {
          if(0x04==T(a)) { /* `a 0 */
            a=r40(a);
            if(KERR_VALUE==a) a=null;
            else if(E(a)||EXIT) { _k(b); *pA++=a; break; }
          }
          if(av&&*av)  {
            if(!strcmp(av,"/")) *pA++=loud(vnul(indexconvergeover(a,b)));
            else if(!strcmp(av,"\\")) *pA++=loud(vnul(indexconvergescan(a,b)));
            else { _k(a); _k(b); *pA++=KERR_RANK; break; }
          }
          else *pA++=kq(13,a,b); /* a b */
        }
        break;
      case 0xda: { /* (f;av) modified-verb wrapper, juxtaposition path */
        K *pw=px(a); K wf=pw[0]; K wav=pw[1];
        char avpbuf[256]; { const char *_s=(T(wav)==-3 && n(wav)>0)?(char*)px(wav):"";
          size_t _l=strnlen(_s,255); memcpy(avpbuf,_s,_l); avpbuf[_l]=0; }
        char *avp=avpbuf;
        /* Issue #2 Pass 2b-step-3 / Pass 4: 0xc3/0xd9 inner -- peel
           and replay through case 0xc3 with combined av. Avoids
           duplicating the ~140-line case 0xc3 body. After Pass
           2b-step-4 flips producers, an adverbed lambda K is
           0xda(c3,av) and lands here instead of case 0xc3.  0xc4
           retired in Pass 4. */
        if(0xc3==s(wf) || 0xd9==s(wf) || 0xd0==s(wf)) {
          /* Pass 3b-5: 0xd9 projection inner -- treat like 0xc3
             for pgreduce_'s c3_apply: val(0xd9) is well-defined,
             and so is val(0xd0) -- an adverbed fixed dyad held as a value
             (h:(1+)'; h'(1 2;3 4), 3 h/0) is the same callable as +[1;]'
             and fne/fapply accept the 0xd0 head.
             and overmonadn/scanmonadn use fe() which routes 0xd9
             through fapply for projection peel. */
          if(0x40==s(b)) { b=r40(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
          int la=strlen(avp);
          int lb=(av && *av)?strlen(av):0;
          if(la+lb>=256) { _k(a); _k(b); *pA++=KERR_LENGTH; break; }
          memcpy(avb,avp,la);
          if(lb) memcpy(avb+la,av,lb);
          avb[la+lb]=0;
          av=avb;
          K wf_owned=k_(wf);
          _k(a);
          a=wf_owned;
          goto c3_apply;
        }
        int vi=-1;
        if(0xc0==s(wf)) { u32 c=ck(wf); vi=c%32; }
        /* Issue #2 Pass 6: 0xc7 builtin-dyad inner (draw/, mul/, etc.) --
           fe()'s case 0xda routes these through avdo for fold/scan
           semantics.  Without this, juxtaposition reports type error
           because the c3_apply branch only handles 0xc0/0xc3/0xd9.
           0xc6 builtin-monad inner (sqrt/, sin') takes the same route:
           fe's 0xda arm has matching branches for both, so g:sqrt/;
           g 16.0 converges like the infix spelling.  File verbs (0xcc/0xcd)
           and linked functions (0xdc) use that route as well when a postfix
           wrapper is held as a value. */
        /* A composition and a data value under an adverb go the same way:
           h:c/ and h:v/ were a type error on every application (h x, n h x),
           having no branch here, where c/x and v/x work (t845).  A data value
           has no valence; under over/scan it takes a do/while controller. */
        int wdata=!s(wf)||0x80==s(wf);
        if(0xc7==s(wf)||0xc6==s(wf)||0xcc==s(wf)||0xcd==s(wf)||0xdc==s(wf)||0xc5==s(wf)||0xd7==s(wf)||wdata) {
          /* h'x: more adverbs, over the derived verb as a whole.  fe() takes
             no adverb-and-argument pair, so h:sin'; h'm and h:mul/; h'm were
             type errors where sin''m and mul/'m work. */
          if(0x45==s(b)) goto held_adv;
          if(0x40==s(b)) { b=r40(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
          if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff
             && left_arg_available_(&pA[-1],
                  wdata ? av_ends_overscan_(avp) :
                  0xc7==s(wf) || 0xcc==s(wf) || 0xcd==s(wf)
                  || ik(val(wf))==2
                  || (ik(val(wf))==1 && av_ends_overscan_(avp)),0)) {  /* dyadic juxtaposition */
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
            *pA++=fep(k_(a),t,b,avp);
          }
          else *pA++=fep(k_(a),0,b,avp);
          _k(a);
          break;
        }
        if(vi<0 || vi>20) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        if(0x40==s(b)) { b=r40(b); if(E(b)||EXIT) { _k(a); *pA++=b; break; } }
        if(*avp) {
          if(0x45==s(b)) { /* adverbs with args, '1 2 */
            if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff&&left_arg_available_(&pA[-1],1,0)) {  /* dyadic juxtaposition */
              ++i;
              t=*--pA;
              if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
              if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
              pb=px(b);
              /* Build a compound av string by concatenating avp + pb[1] */
              int la=strlen(avp); char *pbav=(T(pb[1])==-3)?(char*)px(pb[1]):"";
              int lb=strlen(pbav);
              if(la+lb>=255) { _k(a); _k(b); _k(t); *pA++=KERR_LENGTH; break; }
              char buf[256]; memcpy(buf,avp,la); memcpy(buf+la,pbav,lb); buf[la+lb]=0;
              if(!VST(pb[2])) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
              *pA++=avdop(vi,t,k_(pb[2]),buf);
            }
            else {
              pb=px(b);
              int la=strlen(avp); char *pbav=(T(pb[1])==-3)?(char*)px(pb[1]):"";
              int lb=strlen(pbav);
              if(la+lb>=255) { _k(a); _k(b); *pA++=KERR_LENGTH; break; }
              char buf[256]; memcpy(buf,avp,la); memcpy(buf+la,pbav,lb); buf[la+lb]=0;
              if(!VST(pb[2])) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
              *pA++=avdop(vi,0,k_(pb[2]),buf);
            }
          }
          else if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff&&left_arg_available_(&pA[-1],1,0)) {  /* dyadic juxtaposition */
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
            *pA++=avdop(vi,t,k_(b),avp);
          }
          else if(composition_value(b)) {
            /* compose a derived-verb VALUE with a projection/composition,
               e.g. (g f) where g=|/ and f="."in' -- `(g f) x` == g(f x).
               Mirrors the token-push case 0xda branch; a,b are owned here
               (freed below), so copy both into the verblist. */
            K cvl=tn(0,2); K *pcvl=px(cvl); pcvl[0]=k_(a); pcvl[1]=k_(b);
            K cq=tn(0,2); K *pcq=px(cq); pcq[0]=cvl; pcq[1]=tn(3,0);
            *pA++=st(0xc5,cq);
          }
          else if(s(b)) *pA++=KERR_TYPE;
          else *pA++=avdop(vi,0,k_(b),avp);
        }
        else { *pA++=KERR_PARSE; }
        _k(a); _k(b);
        break;
      }
      case 0x85: /* adverbs alone */
        if(0x43==s(b)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        /* Issue #2 Pass 6: combine nested adverbs.  When b is already
           a 0x45, fold the outer adverb 'a' into b's av string instead
           of nesting 0x45-in-0x45 -- e.g. ' + 0x45('/, args) becomes
           0x45("'/", args), so subsequent juxtaposition with a head
           value sees a flat (av, args) pair. */
        if(0x45==s(b)) {
          K *pb=px(b);
          char *pav_a=(T(a)==-3)?(char*)px(a):"";
          char *pav_b=(T(pb[1])==-3)?(char*)px(pb[1]):"";
          int la=strlen(pav_a), lb=strlen(pav_b);
          if(la+lb>=256) { _k(a); _k(b); *pA++=KERR_LENGTH; break; }
          char comb[256];
          memcpy(comb,pav_a,la);
          memcpy(comb+la,pav_b,lb+1);
          K newav=tnv(3,la+lb,xmemdup(comb,la+lb+1));
          _k(pb[1]);
          pb[1]=newav;
          _k(a);
          *pA++=b;
          break;
        }
        t=tn(0,3); pt=px(t);
        pt[1]=a; pt[2]=b;
        *pA++=st(0x45,t);
        break;
      case 0x41: case 0x81:
        if(0x45==s(b)) { /* adverbs with args. ex: '1 2 3 */
          pb=px(b);
          pb[0]=a;
          *pA++=st(0x43,b);
        }
        else *pA++=kq(13,a,b); /* a b */
        break;
      case 0xc6:
      case 0xc7:
        /* builtin VALUE from a name (f:mul; f/1 2 3, 2 f'x, 2 g 1 2 3):
           mirror the 0xdc branch below -- adverbs dispatch through avdo
           (int-index handles 0xc6/0xc7), and a dyadic builtin pulls an
           optional left arg for dyadic juxtaposition. */
        if(0x45==s(b)) {
          pb=px(b);
          mv=px(pb[1]);
          if(!VST(pb[2])) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
          t=0;
          int cerr=0,ctl=0;
          if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff)
            ctl=ctl_through_adverbs_(&pA[-1],0xc6==s(a),mv,0,&cerr);
          if(cerr) { ++i; _k(a); _k(b); break; }
          if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff
             && left_arg_available_(&pA[-1],
                  ctl || 0xc7==s(a) || (0xc6==s(a) && av_ends_overscan_(mv)),0)) { /* dyadic juxtaposition */
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
          }
          if(s(pb[2])) { p=reduce(k_(pb[2])); if(E(p)||EXIT) { _k(a); _k(b); _k(t); *pA++=p; break; } }
          else p=k_(pb[2]);
          /* monadic builtin + int/predicate left + "/"|"\\" is do-n /
             while (2 f/1.1, {x<100}f/2) -- mirror the inline 0xc6 path */
          if(t && 0xc6==s(a) && (!strcmp(mv,"/")||!strcmp(mv,"\\"))) {
            if(s(t)==0 && (T(t)==1||T(t)==8))
              *pA++ = *mv=='/' ? overmonadn(a,t,p,"") : scanmonadn(a,t,p,"");
            else if(ISF(t) && ik(val(t))==1)
              *pA++ = *mv=='/' ? overmonadb(a,t,p,"") : scanmonadb(a,t,p,"");
            else { _k(a); _k(t); _k(p); *pA++=KERR_TYPE; }
            _k(b);
            break;
          }
          *pA++=avdop(a,t,p,mv);
          _k(b);
        }
        else if(0xc7==s(a) && pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff && left_arg_available_(&pA[-1],1,0)) {
          /* 2 g 1 2 3 -- dyad with a juxtaposed left arg.  0xc6 monads
             never pull one ({x} abs 2 composes instead). */
          ++i;
          t=*--pA;
          if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
          if(!VST(t)||!VST(b)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
          *pA++=builtin(a,t,b);
        }
        else {
          if(!s(b) && T(b)==0 && n(b)==1) { K *pb=px(b); p=k_(pb[0]); _k(b); b=p; }
          else if(!s(b) && T(b)==0 && n(b)==0) { _k(b); b=null; }
          else if(!VST(b)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
          *pA++=builtin(a,0,b);
        }
        break;
      case 0xc5:
        if(0x45==s(b)) {
          pb=px(b);
          K av1=pb[1]; char *pav1=av1?px(av1):"";
          t=0;
          int cerr=0,ctl=0;
          if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff)
            ctl=ctl_through_adverbs_(&pA[-1],1==ik(val(a)),pav1,0,&cerr);
          if(cerr) { ++i; _k(a); _k(b); break; }
          if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff
             &&left_arg_available_(&pA[-1],
                  ctl || ik(val(a))==2 || (ik(val(a))==1 && av_ends_overscan_(pav1)),0)) {  /* dyadic juxtaposition */
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
          }
          if(s(pb[2])) { p=reduce(k_(pb[2])); if(E(p)||EXIT) { _k(a); _k(b); _k(t); *pA++=p; break; } }
          else p=k_(pb[2]);
          /* n q/x, b q\x -- a val-1 composition in do/while position follows
             the same rule as every other monadic callable (mirror the 0xd9
             branch below). */
          if(t && ik(val(a))==1 && (!strcmp(pav1,"/")||!strcmp(pav1,"\\"))) {
            if(s(t)==0 && (T(t)==1||T(t)==8)) { *pA++ = *pav1=='/' ? overmonadn(a,t,p,"") : scanmonadn(a,t,p,""); quiet=0; }
            else if(ISF(t) && ik(val(t))==1) { *pA++ = *pav1=='/' ? overmonadb(a,t,p,"") : scanmonadb(a,t,p,""); quiet=0; }
            else { _k(a); _k(t); _k(p); *pA++=KERR_TYPE; }
            _k(b);
            break;
          }
          /* q/[n;x] bracket spelling of the same forms (mirror av.c's
             monadic-avdo do/while dispatch). */
          if(!t && ik(val(a))==1 && 0x81==s(p) && n(p)==2
             && (!strcmp(pav1,"/")||!strcmp(pav1,"\\"))) {
            K *pp2=px(p); K a0=k_(pp2[0]), x0=k_(pp2[1]);
            if(s(a0)==0 && (T(a0)==1||T(a0)==8)) *pA++ = *pav1=='/' ? overmonadn(a,a0,x0,"") : scanmonadn(a,a0,x0,"");
            else if(ISF(a0) && ik(val(a0))==1) *pA++ = *pav1=='/' ? overmonadb(a,a0,x0,"") : scanmonadb(a,a0,x0,"");
            else { _k(a); _k(a0); _k(x0); *pA++=KERR_TYPE; }
            _k(p); _k(b);
            break;
          }
          *pA++=fep(a,t,p,pav1);
          _k(b);
        }
        else if(!VST(b)) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
        /* (a bare adverb never gets here: the postfix-adverb step above wraps
           the composition as 0xda before this switch) */
        else {
          t=0;
          if(pA>A&&i<nx-1&&0xc0==s(px[i+1])&&ik(px[i+1])==0xff&&left_arg_available_(&pA[-1],ik(val(a))==2,0)) {  /* dyadic juxtaposition */
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
          }
          *pA++=fep(a,t,b,"");
        }
        break;
      case 0xd7: /* held seeded form (10 f/): one more monadic callable.  Its
                    own case applied it and nothing else, so an adverb after it
                    was a type error: g'x, where {g x}'x works (t845). */
      case 0xd0: /* fixed dyad (1+): the same monadic callable as the
                    projection +[1;], so it takes the 0xd9 path below --
                    fe() and fapply() both accept a 0xd0 head.  Its own case
                    used to call fep without the dyadic-juxt detection, so
                    `3 (1+)/0`, `{x<5}k/0` and `2 k\0` dropped the controller
                    and converged forever. */
      case 0xd9: /* Issue #2 Pass 3b-1: simple bare projection juxt
                    -- fe() routes 0xd9 through fapply for inull-fill /
                    nest. Adverbed-projection juxtaposition reaches
                    c3_apply via the 0xda wrapper case below.
                    0xd4 retired in Pass 4. */
held_adv:
        /* Also reached by `goto held_adv` from case 0xda: adverbs after a held
           derived verb (h:mul/; h'x) run over it as over any other callable.
           Nothing below is particular to a projection. */
        if(0x45==s(b)) {
          pb=px(b);
          mv=px(pb[1]);
          if(!VST(pb[2])) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
          K vak=val(a); i32 va=0;
          if(E(vak)) _k(vak); else va=ik(vak);
          int cerr=0,ctl=0;
          if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff)
            ctl=ctl_through_adverbs_(&pA[-1],1==va,mv,
                  i+1<nx && all_assign_targets_(px,nx,i+1,A,pA),&cerr);
          if(cerr) { ++i; _k(a); _k(b); break; }
          /* Issue #2 Pass 6: dyadic-juxt detection -- `n f/x` and
             `n f\x` where f is a 0xd9 projection.  Routes through
             overmonadn/scanmonadn for primitive do/while; otherwise
             falls back to avdo's monadic dispatch. */
          if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff
             && left_arg_available_(&pA[-1],1,
                  i+1<nx && all_assign_targets_(px,nx,i+1,A,pA))
             && ((av_ends_overscan_(mv) && va==1) || va==2 || held_takes_ctl_(a,va) || ctl)) {
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
            /* a projection with two slots left is a dyad: a p/x is each-right,
               a p'x each, as p/[a;x] and p'[a;x] are.  The left argument was
               only ever taken for a monad's do/while, so 10 p/2 3 left the 10
               behind and failed with type (t845). */
            if(va==2 || !av_ends_overscan_(mv)) { *pA++=avdop(a,t,k_(pb[2]),mv); quiet=0; _k(b); break; }
            if(s(t)==0 && (T(t)==1||T(t)==8) && !strcmp(mv,"/")) { *pA++=overmonadnp(a,t,k_(pb[2]),""); quiet=0; }
            else if(ISF(t) && ik(val(t))==1 && !strcmp(mv,"/")) { *pA++=overmonadbp(a,t,k_(pb[2]),""); quiet=0; }
            else if(s(t)==0 && (T(t)==1||T(t)==8) && !strcmp(mv,"\\")) { *pA++=scanmonadnp(a,t,k_(pb[2]),""); quiet=0; }
            else if(ISF(t) && ik(val(t))==1 && !strcmp(mv,"\\")) { *pA++=scanmonadbp(a,t,k_(pb[2]),""); quiet=0; }
            else if(mv[1]) { *pA++=avdop(a,t,k_(pb[2]),mv); quiet=0; }
            else { _k(a); _k(t); *pA++=KERR_TYPE; }
            _k(b);
            break;
          }
          *pA++=avdop(a,0,k_(pb[2]),mv);
          _k(b);
        }
        else *pA++=fep(a,0,b,"");
        break;
      /* 0xd5/0xd6 retired in Pass 4 -- replaced by 0xd9 (handled above). */
      case 0xdc: /* 2:-linked C function followed by an adverb (each/over/scan).
                    Mirrors the 0xd9 0x45 branch: pull an optional left arg for
                    dyadic juxtaposition (`x add/y`), reduce the right args, and
                    dispatch through avdo (which treats 0xdc as callable). */
        if(0x45==s(b)) {
          pb=px(b);
          mv=px(pb[1]);
          if(!VST(pb[2])) { _k(a); _k(b); *pA++=KERR_TYPE; break; }
          t=0;
          if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff
             && left_arg_available_(&pA[-1],ik(val(a))==2 || (ik(val(a))==1 && av_ends_overscan_(mv)),0)) { /* dyadic juxtaposition */
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
          }
          if(s(pb[2])) { p=reduce(k_(pb[2])); if(E(p)||EXIT) { _k(a); _k(b); _k(t); *pA++=p; break; } }
          else p=k_(pb[2]);
          *pA++=avdop(a,t,p,mv);
          _k(b);
        }
        else {
          t=0;
          if(pA>A && i<nx-1 && 0xc0==s(px[i+1]) && ik(px[i+1])==0xff && left_arg_available_(&pA[-1],ik(val(a))==2,0)) { /* dyadic juxtaposition */
            ++i;
            t=*--pA;
            if(s(t)) { t=reduce(t); if(E(t)||EXIT) { _k(a); _k(b); *pA++=t; break; } }
            if(!VST(t)) { _k(a); _k(b); _k(t); *pA++=KERR_TYPE; break; }
          }
          if(t) *pA++=fep(a,t,b,"");
          else *pA++=kq(13,a,b); /* plain juxtaposition -> apply */
        }
        break;
      default: *pA++=kq(13,a,b); /* a b */
      } break;
    }
    /* suspend console, invoke repl */
    if(pA>A&&pA[-1]) {
      if(pA[-1]<EMAX) pA[-1]=kerror(E[pA[-1]]);
      if(E(pA[-1])) {
        if(EFLAG&&!EXIT&&!SIGNAL&&strcmp(sk(pA[-1]),"abort")) {
          /* Look ahead: any unexecuted APPLY_N tokens AFTER the
             failed token? Each one represents a call-site frame
             that the OLD 0x44 path would have had its own
             pgreduce_ (and own subrepl) for. APPLY_N's inline
             arg evaluation collapsed those frames into this one;
             we emulate them below so `'` walks levels the same
             way and `:val` continues into the pending call. */
          int apn_pending=0;
          for(u64 k=i+1;k<nx;k++) {
            if(s(px[k])==0xb0) { ++apn_pending; }
          }
          /* Faux `inpl` for the arg-eval phase: the OLD path was
             inside r41()'s inpl=1 region when an arg errored, so
             printerror chose the multi-line `<line0> ... + N`
             format. Match that for APPLY_N's inline-arg eval. */
          int inpl0=inpl;
          if(apn_pending>0) inpl=1;
          printerror(pA[-1],x0,i);
          ++ecount;
          pA[-1]=repl();
          /* Walk up each collapsed call-site frame for SIGNAL (`'`). */
          while(apn_pending>0 && SIGNAL==0 && pA>A && pA[-1]
                && E(pA[-1]) && !strcmp(sk(pA[-1]),"")  /* SIGNAL */
                && EFLAG && !EXIT) {
            --apn_pending;
            /* Once we cross out of the innermost call-site (no more
               APPLY_N pending), we are at the statement's open-code
               level again -- restore inpl for the final caret. */
            if(apn_pending==0) inpl=inpl0;
            printerror(pA[-1],x0,0);
            ++ecount;
            pA[-1]=repl();
          }
          inpl=inpl0;
          /* If the user substituted a value (`:val`) AND there is a
             pending call-site (APPLY_N) ahead, continue the loop
             with `val` in place of the failed token so the call
             proceeds with the substituted arg. Without a pending
             APPLY_N the substitute means "this whole frame returns
             val" (matching the OLD path's per-frame semantics), so
             fall through to break. */
          if(apn_pending>0 && pA>A && pA[-1] && !E(pA[-1])) continue;
        }
        break;
      }
    }
    if(RETURN) break;
    if(EXIT) { quiet=1; break; }
  }
  v=pA>A?*--pA:0;
  if(s(v)) {
    if(0x42==s(v)) v=r42(v);
    else if(0x83==s(v)) {
      /* `stmt;`: the marker is the statement's value, but the item below it is still
         evaluated -- `f;` resolves f, `(a:5);` assigns, `(g[];1);` calls g, `'"msg";`
         signals -- and its error is reported like a last value's.  (It used to be freed
         unreduced unless it was a call node, and that node's error went unreported: `f;1+1`
         was 2, `(g[];1);2` never called g.) */
      if(pA>A) {
        K x=*--pA;
        if(0x42==s(x)) x=r42(x);
        x=rlast(x,x0,i>=2?(int)(i-2):0);
        if((x&&E(x))||EXIT) v=x; else _k(x);
      }
    }
  }
  while(pA>A) _k(*--pA);
  if(s(v)) v=rlast(v,x0,(int)(i?i-1:i));
  *qp=quiet;
  --d;
  if(A2) xfree(A2);
  return v;
}

K pgreduce(K x, int p) {
  K r=null,a,*px;
  int n,timer=0;
  u64 i;
  if(!x) return r;
  if(6==tx) return r;
  if(!nx) return r;
  px=px(x);
  for(i=0;i<nx;i++) {
    K z=px[i]; K *pz=px(z); /* (values;index;stmt;line;file;gline;ggline) */
    K *values=px(pz[0]);
    if(!(n=n(pz[0]))) { r=null; if(timer) { timer=0; printf("%f\n",timer_stop()); r=null; } continue; }
    if(1<n&&0xc0==s(values[1])) {
      if(ck(values[1])==254) { EXIT=t(1,0); return null; }
      else if(ck(values[1])==253) { /* \t */
        timer=1;
        timer_start();
        r=null;
        continue;
      }
      else if(ck(values[1])==252) { /* \l */
        a=k_(values[0]);
        if(!a) { r=null; continue; }
        char *s=xstrndup((char*)px(a),na);
        r=load(s,2);
        _k(a);
        xfree(s);
        if(E(r)) return r;
        continue;
      }
      else if(ck(values[1])==251) { /* \p */
        a=values[0];
        if(!s(a)&&ta==1) { precision=ik(a); if(precision>17) precision=17; if(precision<0) precision=0; }
        else if(ta==6) printf("%d\n",precision);
        else { r=kerror("parse"); continue; }
        r=null;
        continue;
      }
      else if(ck(values[1])==250) { /* \v */
        kdump(0);
        r=null;
        continue;
      }
      else if(ck(values[1])==249) { /* \V */
        kdump(1);
        r=null;
        continue;
      }
      else if(ck(values[1])==248) { /* \p */
        a=values[0];
        if(!s(a)&&ta==1) { zeroclamp=ik(a); if(zeroclamp!=0) zeroclamp=1; }
        else if(ta==6) printf("%d\n",zeroclamp);
        else { r=kerror("parse"); continue; }
        r=null;
        continue;
      }
      else if(ck(values[1])==242) { /* \j */
        a=values[0];
        if(!s(a)&&ta==1) { jindent=ik(a); if(jindent>16) jindent=16; if(jindent<0) jindent=0; }
        else if(ta==6) printf("%d\n",jindent);
        else { r=kerror("parse"); continue; }
        r=null;
        continue;
      }
      else if(ck(values[1])==247) { /* \e */
        a=values[0];
        if(!s(a)&&ta==1) EFLAG=ik(a);
        else if(ta==6) printf("%d\n",EFLAG);
        else { r=kerror("parse"); continue; }
        r=null;
        continue;
      }
      else if(ck(values[1])==246) { /* \d */
        a=k_(values[0]);
        if(!a) { r=null; continue; }
        r=dir_(a);
        continue;
      }
      else if(ck(values[1])==245) { /* \m i [PORT] */
        a=values[0];
        if(!s(a)&&ta==1) {
          K e=ipc_listen(ik(a),IPC_MODE_ITER);
          r = e ? e : null;
        }
        else if(ta==6) { printf("%d\n",ipc_listen_port_for(IPC_MODE_ITER)); r=null; }
        else { r=kerror("parse"); continue; }
        continue;
      }
      else if(ck(values[1])==244) { /* \m f [PORT] */
        a=values[0];
        if(!s(a)&&ta==1) {
          K e=ipc_listen(ik(a),IPC_MODE_FORK);
          r = e ? e : null;
        }
        else if(ta==6) { printf("%d\n",ipc_listen_port_for(IPC_MODE_FORK)); r=null; }
        else { r=kerror("parse"); continue; }
        continue;
      }
      else if(ck(values[1])==243) { /* \m (bare): both ports */
        printf("i %d\nf %d\n",
               ipc_listen_port_for(IPC_MODE_ITER),
               ipc_listen_port_for(IPC_MODE_FORK));
        r=null;
        continue;
      }
    }
    pgdiscard=(p||i<nx-1);  /* p mode: value feeds only the quiet-gated echo */
    r=pgreduce_(px[i],&quiet);
    if(E(r)) {
      if(cs!=gs) return r;
      if(!REPL && EFLAG) return r;
    }
    if(EXIT) { _k(r); return null; }
    if(timer) {
      if(E(r)) kprint(r,"","\n","");
      else { _k(r); printf("%f\n",timer_stop()); r=null; }
    }
    else if(p) {
      if(quiet) { _k(r); quiet=0; }
      else if(6==T(r)) ;
      else kprint(r,"","\n","");
    }
    else if(i<nx-1 && !RETURN) {
      _k(r);
    }
    timer=0;
    if(RETURN) {
      if(!REPL) RETURN=0;
      if(cs!=gs) break;                 /* local scope: propagate up */
      /* global top-level: a return stops the statement list the same way in
         file load (opencode) and the REPL.  Previously the REPL fell through
         and kept evaluating, so `:2.0;3.0;4.0` yielded 4.0 instead of 2.0 and
         leaked the held return value when the next statement overwrote r.
         Only an embedded eval (!REPL && !opencode, e.g. value"...") still lets
         RETURN propagate to its caller. */
      if(REPL || opencode) break;
    }
  }
  return r;
}

static K listbc(pgs *s, pn *b, int t);

/* Wrap a lex-emitted modified-verb K (subtype 0xc1, payload string like
   "+/'") into the new 0xda 2-tuple representation: pf[0] = primitive verb
   K t(1, st(0xc0, code)), pf[1] = bare adverb string. The dyad/monad
   intent (was 0xc2 vs 0xc1 in the old shape) lives in the inner verb
   K's encoding: code = 32+vi for monad, 64+vi for dyad. Used at every
   parse-/bc-time site that copies an AST verb K into runtime data so
   no live 0xc1/0xc2 K's leak past the parser. Steals nothing -- caller
   still owns mv_k. Returns a fresh K. */
static K wrap_mv_to_da(K mv_k, int dyad) {
  char *mv=(char*)px(mv_k);
  if(!*mv) return KERR_PARSE;
  char *vp=strchr(P,*mv);
  if(!vp || vp-P>20) return KERR_PARSE;
  int vi=vp-P;
  K f=t(1,st(0xc0,(K)((dyad?64:32)+vi)));
  int alen=strlen(mv+1);
  K av=tn(3,alen);
  if(alen) memcpy((char*)px(av),mv+1,alen);
  K w=tn(0,2);
  K *pw=px(w);
  pw[0]=f;
  pw[1]=av;
  return st(0xda,w);
}

/* k_() if the K is anything other than the lex-emitted 0xc1 modified-verb,
   otherwise wrap into 0xda. Used at every bc()/list19() site that copies
   an AST verb K into runtime data (compositions, fixed dyads, the verb
   list of `(+/#)`, etc.). The dyad parameter records call-site intent
   (encoded into the inner 0xc0 verb K); fe() ignores it but pgreduce_'s
   outer 0xda case uses it to decide pop count. For nested storage in
   0xc5/0xd0 the inner verb is always consumed via fe(), so the encoding
   choice doesn't affect dispatch -- pass `dyad` if the surrounding
   construct is dyadic, monad otherwise. */
static K dupwrap_mv(K v, int dyad) {
  if(0xc1==s(v)) return wrap_mv_to_da(v,dyad);
  return k_(v);
}

/* Pass 1b: wrap a parser-emitted 0xc7 builtin-dyad K whose name has a
   trailing adverb suffix (e.g. "draw/", "atan2\\") into the 0xda (f;av)
   shape. This replaces the old 0xc7->0xdb subtype rewrite at parse
   time so the modified-builtin-dyad value composes the same way as
   modified primitive verbs (0xc0+adverbs in 0xda). The inner f is a
   fresh 0xc7 K whose name is the adverb-stripped base; the av string
   carries the trailing adverb chars. Caller still owns c7_k. */
static K wrap_c7_to_da(K c7_k) {
  if(4!=T(c7_k)) return KERR_PARSE; /* int-index builtins carry no name to split (dead post-de-glue) */
  char *full=sk(c7_k);
  size_t fn=strlen(full);
  size_t avstart=fn;
  while(avstart>0 && strchr("'/\\",full[avstart-1])) --avstart;
  if(avstart==0 || avstart==fn) return KERR_PARSE; /* shouldn't happen: hasav was true */
  char base[64];
  if(avstart>=sizeof(base)) return KERR_PARSE;
  memcpy(base,full,avstart); base[avstart]=0;
  K f=t(4,st(0xc7,sp(base)));
  K av=tn(3,fn-avstart);
  if(fn>avstart) memcpy((char*)px(av),full+avstart,fn-avstart);
  K w=tn(0,2); K *pw=px(w);
  pw[0]=f;
  pw[1]=av;
  return st(0xda,w);
}

static int is_headless_chain(pn *n);
K list19(pgs *s, pn *a);
static K train_member_bc(pgs *s, pn *a);
K list19(pgs *s, pn *a) {
  K r=0;
  K v=tn(0,2); K *pv=px(v);
  pv[0]=pv[1]=0;
  /* A headless bracket chain whose hole was never filled means no head ever
     attached (e.g. `'[3][3]`, `do[" "][1;2]` -- an adverb/control verb can't
     head a bracket chain).  Reject it rather than walk into the NULL hole.
     The explicit a[0]/a[1] checks also keep the static analyzer happy about
     the unconditional derefs below (is_headless_chain already covers a[0]). */
  if(is_headless_chain(a) || !a->a[0] || !a->a[1]) { _k(v); return kerror("parse"); }
  /* A nested t19 apply chain f[i][j]... (each level a single t4 bracket)
     flattens to ONE 0x40 multi-apply so the bracket groups evaluate
     left-to-right -- matching the old t40 path and keeping f[a:1][a+1]==3.
     Plain nested 0x44 evaluates the outer arg first (right-to-left). */
  if(a->a[1] && a->a[1]->t==4 && a->a[0] && a->a[0]->t==19) {
    int depth=0; pn *n=a, *head=0;
    for(;;){
      if(!(n->a[1] && n->a[1]->t==4)) { depth=0; break; }
      depth++;
      if(n->a[0]->t!=19) { head=n->a[0]; break; }
      n=n->a[0];
    }
    if(depth>1 && head && head->t!=7) {
      K w=tn(0,depth); K *pw=px(w);
      n=a; for(int idx=depth-1; idx>=0; idx--){ pw[idx]=listbc(s,n->a[1],0x41); n=n->a[0]; }
      if(head->t==1) pv[0]=dupwrap_mv(head->v,0);
      else if(head->t==19) {
        pv[0]=list19(s,head);
        if(E(pv[0])) { K e=pv[0]; pv[0]=0; _k(w); _k(v); return e; }
      }
      /* A parenthesised head, (m)[1][0]: the group is a sub-program that
         r44 reduces to its value before the brackets apply.  It has no noun
         of its own, so the else below made the chain a parse error where
         (m)[1] and m[1][0] both work (t846). */
      else if(head->t==6) pv[0]=listbc(s,head,0x42);
      else pv[0]=k_(head->n);
      pv[1]=st(0x40,w);
      return st(0x44,v);
    }
  }
  if(a->a[1]->t==4) {
    if(a->a[0]->t==7) {

      pn *q=a->a[0];
      K v3=tn(0,q->m); K *pv3=px(v3);
      for(int i=0;i<q->m;++i) {
        pv3[i]=train_member_bc(s,q->a[i]);
        if(E(pv3[i])) { K e=pv3[i]; pv3[i]=0; _k(v3); _k(v); return e; }
      }
      K w=tn(0,2); K *pw=px(w);
      pw[0]=v3;
      pw[1]=tn(3,0); /* adverbs */
      pv[0]=st(0xc5,w);

    }
    else if(a->a[0]->t==19) {
      pv[0]=list19(s,a->a[0]);
      if(E(pv[0])) { K e=pv[0]; pv[0]=0; _k(v); return e; }
    }
    /* f in `f[a;b]` (4-args). Wrap a lex 0xc1 modified verb. */
    else if(a->a[0]->t==1) pv[0]=dupwrap_mv(a->a[0]->v,0);
    else if(a->a[0]->t==6) pv[0]=listbc(s,a->a[0],0x42);  /* (m)[1], as above */
    else pv[0]=k_(a->a[0]->n);
    pv[1]=listbc(s,a->a[1],0x41);
    r=st(0x44,v);
  }
  else { fprintf(stderr,"fatal\n"); exit(1); }
  return r;
}

/* Compile one t==7 train member.  Projections are ordinary callable values,
   not primitive leaves: retain their 0x44 application wrapper for rc5() to
   reduce at execution time.  Singleton parentheses preserve verb class and
   can be peeled here because the enclosing t==7 already supplies grouping. */
static K train_member_bc(pgs *s, pn *a) {
  char *p;
  if(a && a->t==6 && a->member) return listbc(s,a,0x42);  /* a value: {x*2} abs floor */
  while(a && a->t==6 && a->m==1 && a->a[0]) a=a->a[0];
  if(!a) return KERR_PARSE;
  if(a->t==19) return list19(s,a);
  if(a->t==11) {
    K v=tn(0,2); K *pv=px(v);
    if(a->a[0]->t==6) pv[0]=listbc(s,a->a[0],0x42);
    else pv[0]=k_(a->a[0]->n);
    if(s(a->v)) pv[1]=dupwrap_mv(a->v,1);
    else {
      p=strchr(P,a->v);
      if(!p) { _k(v); return KERR_PARSE; }
      pv[1]=t(1,st(0xc0,p-P));
    }
    return st(0xd0,v);
  }
  if(a->t!=1) return KERR_PARSE;
  if(s(a->v)) return dupwrap_mv(a->v,0);
  p=strchr(P,a->v);
  if(!p) return KERR_PARSE;
  return t(1,st(0xc0,p-P));
}

static int hasav(pn *a) {
  /* Issue #2 Pass 6 cleanup: only 0xda(c3,av) carries an adverb at
     AST-prep time now -- names and lambdas no longer embed adverb
     chars in their text, so the legacy `strchr("'/\\",name[-1])`
     and pf[3] checks are gone. */
  if(a->t==2 && 0xda==s(a->n)) {
    K *pw=px(a->n);
    if(0xc3==s(pw[0])) return 1; /* 0xc4 retired */
  }
  return 0;
}

/* Returns the inline-arg-count if this f[a;b;c]-style call can be emitted as
   inline RPN ending in an APPLY_N token, else returns -1.
   Conditions:
     - a->t == 19 (call site)
     - a->a[1]->t == 4 (plist, not 40 = [][])
     - all sub-stmts of the plist are non-null (no elided slots)
     - a->a[0]->t == 2 (named/literal callable) or a->a[0]->t == 19 (nested
       call which itself is inlinable)
     - arg count fits in the low byte of an APPLY_N token (limit 255)
     - a->lv == 0 (not an assignment LHS — those need to stay 0x44 so the
       :/:: dyad case can amend in place). */
/* A sub-statement is "stack-balanced" iff its emitted RPN tokens push
   exactly one value to the eval stack with no spillover. This is what
   APPLY_N's shared frame requires. The OLD 0x44 path runs each sub-stmt
   in its own pgreduce_ frame so it doesn't care, but we do.

   Conservative rules (errs toward the OLD 0x44 path):
   - t==2 leaf (literal / var-ref): always pushes one value. OK.
   - t==19 call: produces one value if it's itself inlineable, otherwise
     falls back to a single 0x44 token. Either way: net +1.
   - t==1 with a built-in dyad verb subtype (0xc7) AND both kids
     populated AND each kid itself balanced: emits kids' tokens then a
     dyad verb that pops 2 and pushes 1. Net +1, no interaction with
     prior stack. Covers c-2, 1+2, etc. — the L4 case in t/p005.
   - All other t==1 forms are rejected. In particular we exclude
     assignments (':', '::', '+:', etc.), monads, control verbs, and
     anything where the verb has only one operand on the inline RPN
     stream — those forms either pull state from the shared stack or
     have side-effect ordering that the OLD 0x44 path's per-sub-stmt
     pgreduce_ frame protects (see parse.k / t/t571 for the canonical
     case that broke). */
static int is_balanced_substmt(pn *p) {
  if(!p) return 0;
  if(p->t==2) return 1;
  if(p->t==19) return 1;
  if(p->t==1) {
    if(p->m!=2 || !p->a[0] || !p->a[1]) return 0;
    K v = p->v;
    K vsub = s(v);
    /* Two flavours of verb token end up emitted into the RPN stream:
         (a) explicit subtype tokens (0xc7 plain dyad, 0xc2 dyad-with-
             adverb-ready, etc.) — those have non-zero subtype.
         (b) "small char" verbs ('+', '-', '*', '%', ',', '!', '#', etc.)
             stored as the raw byte. bc() emits these as
             t(1, st(0xc0, code)) and pgreduce_'s case 0xc0 dispatches.
             They have s(v)==0 and v is in the printable-ASCII range.

       Both forms pop 1 or 2 and push 1 when fully applied. We accept
       (a)'s 0xc7 (plain builtin dyad) and (b)'s small-char verbs
       here, but exclude assignment and control tokens explicitly.
       Note: modified verbs (was 0xc2) are now wrapped in 0xda in
       bc(), so they never appear here as AST node values either. */
    if(vsub == 0) {
      /* small-char verb. Reject ':' (assignment) outright. The remaining
         small-char dyads/monads are stack-safe when fully applied. */
      if(v == 58) return 0;          /* ':' */
      if(v < 32 || v > 127) return 0;
    }
    else if(vsub != 0xc7) {
      return 0;
    }
    return is_balanced_substmt(p->a[0]) && is_balanced_substmt(p->a[1]);
  }
  return 0;
}

static int can_inline_call_uncached(pn *a) {
  if(!a || a->t!=19) return -1;
  if(a->lv) return -1;
  if(!a->a[1] || a->a[1]->t!=4) return -1;
  pn *plist=a->a[1];
  /* If every arg is a pure literal (t==2 leaf with non-var-ref n), the
     OLD 0x44 path wins: the parser pre-built a single token holding
     the full call shape, so r44 fires off the end-of-stmt branch with
     zero per-arg pgreduce_ iterations. APPLY_N would tokenize each
     arg and walk the main loop N times for the same result. Skip
     inlining in that case so L2 (do[t;f[1;2;3]]) keeps the OLD speed.
     Calls with at least one variable, sub-call, or expression arg
     still benefit from APPLY_N's shared-frame inlining. */
  int all_literal = 1;
  for(int i=0;i<plist->m;i++) {
    pn *p=plist->a[i];
    if(!p) return -1;
    if(p->t==2 && p->n==0) return -1;    /* elided slot (e.g., f[;2]) */
    if(!is_balanced_substmt(p)) return -1;
    if(all_literal) {
      if(p->t!=2) all_literal = 0;
      else if(s(p->n) == 0x40) all_literal = 0;  /* variable reference */
    }
  }
  if(all_literal && plist->m > 0) return -1;
  if(plist->m > 255) return -1;
  pn *fnode=a->a[0];
  if(!fnode) return -1;
  /* t==2 leaf: bc() emits the K stored in fnode->n directly (lambda
     literal, stored 0x40 variable ref, etc.). Always inlinable. */
  if(fnode->t==2) return plist->m;
  /* t==1 verb-position: bc() emits K stored in fnode->v. The inline RPN
     path requires the emitted token to be pushed onto the eval stack
     unchanged; built-in verbs / stdlib dyads / control tokens are
     processed inline by pgreduce_ (case 0xc6/0xc7/0xca/...) and would
     consume operands meant for our APPLY_N. So we only accept the
     stable-pushable subtypes here. */
  if(fnode->t==1) {
    K fv=fnode->v;
    K sub=s(fv);
    if(sub==0x40) return plist->m;       /* variable reference */
    return -1;                           /* builtin verb / control token */
  }
  if(fnode->t==19) {
    if(can_inline_call_uncached(fnode) < 0) return -1;
    return plist->m;
  }
  return -1;
}

/* Caches the result on the pn so bc()'s second pass can re-query after the
   children have been emitted (which clobbers their ->n). */
static int can_inline_call(pn *a) {
  if(!a || a->t!=19) return -1;
  if(a->call_n != -2) return a->call_n;
  a->call_n = can_inline_call_uncached(a);
  return a->call_n;
}

/* Mark t==19 nodes that are LHS of an assignment as lvalue, so bc()'s
   inline path leaves them as a 0x44 token for the assignment dyad. Walks
   the AST recursively. The lvalue forms we detect:
     a:1, a[i]:1               -- v is the literal ':' char (58)
     a::1, d[`a]::1            -- v carries subtype 0x82
     a+:1, a[i]+:1, etc.       -- v carries subtype 0x85 (amend dyad)
     0xff wrappers around 0x85 -- the parser sometimes nests an amend
                                  inside a t==1 with v==0xff
   In all of these, a->a[0] is the lvalue side. */
static int is_assign_verb(K v) {
  if(v==58) return 1;          /* a:1 / a[i]:1 -- raw colon char */
  if(0x82==s(v)) return 1;     /* a::1 / d[`a]::1 */
  if(0x85==s(v)) return 1;     /* amend wrapper */
  if(0x8c==s(v)) return 1;     /* alt amend (just in case the parser uses it) */
  if(0xce==s(v)) return 1;     /* a+:1 / d[`a]+:1 */
  if(0xcf==s(v)) return 1;     /* a+: */
  return 0;
}

static void mark_lvalues(pgs *s, pn *a, int d) {
  if(!a || s->overflow) return;
  if(d>maxr || (!(d&7)&&stack_low())) { s->overflow=1; return; }  /* tree too deep: a recursive walk (this,
                               bc, can_inline_call) would overflow the C stack.  Flag
                               it -> bc bails, pgparse raises "stack".  Piggybacks on
                               the traversal bc already does, so no extra pass. */
  if(a->t==1) {
    int isassign=is_assign_verb(a->v);
    /* 0xff wraps an amend in some grammars: q=t==1 with v==0xff and the
       inner amend at q->a[0] (a t==1 with v==0x85). The inner's a[0]
       remains the lvalue. */
    if(!isassign && a->v==0xff && a->m>=1 && a->a[0] && a->a[0]->t==1
       && is_assign_verb(a->a[0]->v)) {
      pn *inner=a->a[0];
      if(inner->m>=1 && inner->a[0] && inner->a[0]->t==19)
        inner->a[0]->lv=1;
    }
    if(isassign && a->m>=1 && a->a[0] && a->a[0]->t==19) {
      a->a[0]->lv=1;
    }
  }
  for(int i=0;i<a->m;i++) mark_lvalues(s,a->a[i],d+1);
}

static void bc(pgs *s, pn *a, K values, K index, K line, int *vm) {
  char *t;
  pn **s0,**s1;
  int i0=0,i1=0,i0m=1024,i1m=1024,i,j=0;
  K *pvalues=px(values);
  int *pindex=px(index);
  int *pline=px(line);
  mark_lvalues(s,a,0);
  if(s->overflow) return;  /* parse tree too deep (mark_lvalues) -> pgparse raises "stack" */
  s0=xmalloc(sizeof(pn*)*i0m);
  s1=xmalloc(sizeof(pn*)*i1m);
  s0[++i0]=a;
  while(i0) {
    a=s0[i0--];
    if(++i1==i1m) { i1m<<=1; s1=xrealloc(s1,sizeof(pn*)*i1m); }
    s1[i1]=a;
    if(a->t==6) continue; /* klist () */
    if(a->t==4) continue; /* plist [] */
    if(a->t==19) {
      /* Inline RPN for f[args]: push f, then each arg sub-stmt. The plist
         node itself is NOT pushed; we synthesize an APPLY_N token in the
         emit pass. Falls back to single-token list19() when not inlinable.
         gk v1 evaluates parameter lists left-to-right (see doc/v1.md), so
         we want first-source-arg evaluated first. The parser stores
         plist->a in reverse-source order, so we iterate it backward here.
         Net result of bc()'s two passes: emission is
           f-tokens, first-source-tokens, ..., last-source-tokens, APPLY_N
         which matches rl()'s convention (plist[0] = first source) that
         lambda binding (x = plist[0]) expects. */
      int N=can_inline_call(a);
      if(N>=0) {
        if(++i0==i0m) { i0m<<=1; s0=xrealloc(s0,sizeof(pn*)*i0m); }
        s0[i0]=a->a[0];
        pn *plist=a->a[1];
        for(int k=plist->m-1;k>=0;--k) {
          if(++i0==i0m) { i0m<<=1; s0=xrealloc(s0,sizeof(pn*)*i0m); }
          s0[i0]=plist->a[k];
        }
      }
      continue;
    }
    if(a->t==11) continue; /* 1+ */
    if(a->t==7) continue; /* +- */
    /* Operands are evaluated right to left, but tokens are emitted left
       operand first and an inlined f[args] (APPLY_N) runs as soon as its
       token is reached: p[x]*p[y] ran p[x] first.  A bracket application
       that is the LEFT operand of a dyad or of a juxtaposition is therefore
       not inlined; it stays the single unreduced 0x44 token that f[1] with
       literal arguments already is, and the verb reduces it after its right
       operand. */
    if(a->t==1 && a->m>1 && a->a[0] && a->a[1] && a->a[0]->t==19) a->a[0]->call_n=-1;
    for(i=0;i<a->m;i++) {
      if(!a->a[i]) continue;
      if(++i0==i0m) { i0m<<=1; s0=xrealloc(s0,sizeof(pn*)*i0m); }
      s0[i0]=a->a[i];
    }
  }
  while(i1) {
    a=s1[i1--];
    pindex[j]=a->i;
    pline[j]=a->line;
    if(a->t==1) {
      if(0xc1==s(a->v)) {
        /* Wrap into 0xda (f;av) so pgreduce_, fe, etc. see the new
           composable shape. Dyad intent (was the 0xc1->0xc2 rewrite)
           is encoded in the inner verb K. */
        pvalues[j++]=wrap_mv_to_da(a->v,!!a->a[0]);
      }
      else if(0xc7==s(a->v)) {
        if(a->a[1]&&!a->a[0]&&hasav(a)) {
          /* draw/2 3 4 -- monadic apply of a builtin dyad with an
             adverb. Pass 1b: wrap into 0xda (f;av) instead of the
             old 0xc7->0xdb subtype rewrite. */
          pvalues[j++]=wrap_c7_to_da(a->v);
        }
        else pvalues[j++]=k_(a->v);
      }
      else if(0xca==s(a->v)) {
        if(a->a[1]&&!a->a[0]&&hasav(a)) a->v=(a->v&~((K)0xff<<48))|(K)0xc9<<48;  /* mul/x */
        pvalues[j++]=k_(a->v);
      }
      else if(0xce==s(a->v)) {
        if(a->a[0]&&!a->a[1]) a->v=(a->v&~((K)0xff<<48))|(K)0xcf<<48;
        pvalues[j++]=k_(a->v);
      }
      else if(0xc6==s(a->v)||0xc7==s(a->v)||0xc9==s(a->v)
            ||0xd1==s(a->v)||0xd2==s(a->v)||0xd3==s(a->v)||0xcc==s(a->v)
            ||0xcd==s(a->v)||0xcb==s(a->v)||0x85==s(a->v)||0x82==s(a->v)
            ||0xd8==s(a->v)) {
        pvalues[j++]=k_(a->v);
      }
      else if(a->v==0xff) pvalues[j++]=t(1,st(0xc0,(u8)0xff));
      else if((t=strchr(P,a->v))) pvalues[j++]=t(1,st(0xc0,(a->a[0]?64:32)+t-P));
      else pvalues[j++]=t(1,st(0xc0,a->v)); /* sys */
    }
    else if(a->t==2) { pvalues[j++]=a->n; a->n=0; }
    else if(a->t==6) { pvalues[j++]=listbc(s,a,0x42); } /* klist */
    else if(a->t==4) { pvalues[j++]=listbc(s,a,0x41); } /* plist */
    else if(a->t==19) {
      int N=can_inline_call(a);
      if(N>=0) pvalues[j++]=t(1,st(0xb0,N)); /* APPLY_N */
      else { /* f[x] aka 0x44 subtype */
        K z=list19(s,a);
        pvalues[j++]=z<EMAX?kerror(E[z]):z; /* a 0x84 token routes through the eval error funnel; a bare sentinel would skip it (case-0 continue) */
      }
    }
    else if(a->t==11) {  /* 1+ */
      K v=tn(0,2); K *pv=px(v);
      if(a->a[0]->t==6) pv[0]=listbc(s,a->a[0],0x42);
      else pv[0]=k_(a->a[0]->n);
      if(s(a->v)) {
        /* 0xd0 fixed dyad: verb in dyadic position (e.g. 5+/x) */
        pv[1]=dupwrap_mv(a->v,1);
      }
      else {
        t=strchr(P,a->v);
        pv[1]=t(1,st(0xc0,t-P));
      }
      pvalues[j++]=st(0xd0,v);
    }
    else if(a->t==7) {  /* +- */
      K v=tn(0,a->m); K *pv=px(v);
      K e=0;
      for(int i=0;i<a->m&&!e;++i) {
        pv[i]=train_member_bc(s,a->a[i]);
        if(E(pv[i])) { e=pv[i]; pv[i]=0; }
      }
      if(e) { _k(v); pvalues[j++]=e<EMAX?kerror(E[e]):e; } /* a 0x84 token routes through the eval error funnel; a bare sentinel would skip it (case-0 continue) */
      else {
        K w=tn(0,2); K *pw=px(w);
        pw[0]=v;
        pw[1]=tn(3,0); /* adverbs */
        pvalues[j++]=st(0xc5,w);
      }
    }
    /* node will be freed in pgfree() */
    if(j==*vm) {
      *vm<<=1;
      values=kresize(values,*vm); pvalues=px(values);
      index=kresize(index,*vm); pindex=px(index);
      line=kresize(line,*vm); pline=px(line);
    }
  }
  n(values)=j;
  n(index)=j;
  n(line)=j;
  xfree(s0);
  xfree(s1);
}
static K listbc(pgs *s, pn *a, int t) {
  K *pz,stmt,*pv;
  int i,k=0,vm,constants=1;
  K z=prnew(a->m);
  pz=px(z);
  for(i=0;i<a->m;i++) {
    if(!a->a[i]) continue;
    vm=8;
    pz[k]=tn(0,7);
    K values=tn(0,vm); n(values)=0;
    K index=tn(1,vm); n(index)=0;

    if(s->stmt) stmt=k_(s->stmt);
    else {
      char *q=s->p;
      if(opencode) stmt=ksplit(q,"\r\n");
      else {
        char q0=q[strlen(q)-1];
        q[strlen(q)-1]='}';
        stmt=ksplit(q,"\r\n");
        q[strlen(q)-1]=q0;
      }
    }

    K line=tn(1,vm); n(line)=0;
    ((K*)px(pz[k]))[0]=values;
    ((K*)px(pz[k]))[1]=index;
    ((K*)px(pz[k]))[2]=stmt;
    ((K*)px(pz[k]))[3]=line;
    ((K*)px(pz[k]))[4]=tnv(3,strlen(s->file),xmemdup(s->file,1+strlen(s->file)));
    ((K*)px(pz[k]))[5]=t(1,(u32)a->line); // gline
    ((K*)px(pz[k]))[6]=t(1,(u32)s->fileline); // ggline
    bc(s,a->a[i],values,index,line,&vm);
    if(n(values)==1) {
      pv=px(values);
      if(0x40==s(pv[0])) constants=0;
      if(s(pv[0])) constants=0;
    }
    else constants=0;
    ++k;
  }
  n(z)=k;
  if(constants && 0x41==t) {
    K r,*pr,*pz;
    if(n(z)) {
      r=tn(0,n(z)); pr=px(r);
      pz=px(z);
      i(n(z),pr[i]=k_(((K*)px(((K*)px(pz[n(z)-i-1]))[0]))[0]))
      i(n(z),if(!pr[i]) pr[i]=inull)
    }
    else {
      r=tn(0,1); pr=px(r);
      pr[0]=null;
    }
    _k(z);
    return st(0x81,r);
  }
  else return st(t,z);
}

/* parse node allocation with global tracking for memory management */
pn* pnnew(pgs *s, int t, K v, K n, int m, int f) {
  pn *r=xmalloc(sizeof(pn));
  r->t=t;
  r->v=v;
  r->n=n;
  r->m=m;
  r->f=f;
  r->i=-1;
  r->grouped=0;
  r->member=0;
  r->lv=0;
  r->call_n=-2;
  r->a=m?xcalloc(m,sizeof(pn*)):0;

  /* add to the global node array, grow if needed */
  if(s->node_count == s->node_max) {
    s->node_max = s->node_max ? s->node_max << 1 : 64;  /* start with 64, double when full */
    s->all_nodes = xrealloc(s->all_nodes, s->node_max * sizeof(pn*));
  }
  s->all_nodes[s->node_count++] = r;

  return r;
}
pn* pnnewi(pgs *s, int t, K v, K n, int m, int f, int i, int line) {
  pn *r=pnnew(s,t,v,n,m,f);
  r->i=i;
  r->line=line;
  r->file=pfile;
  r->gline=gline;
  return r;
}

void pnfree(pn *n) {
  if(n->n>>48) _k(n->n); /* if tagged */
  if(n->v>>48) _k(n->v); /* if tagged */
  if(n->m) {
    /* no recursive freeing - let pgfree() handle all nodes */
    xfree(n->a);
  }
  xfree(n);
}

#define V(x) ((x)->t&1)

static void r000(pgs *s) { /* $a > s */
  bc(s,s->V[s->vi],s->values,s->index,s->line,&s->valuesmax);
}
static void r001(pgs *s) { /* s > e se */
  pn *a=s->V[s->vi];
  --s->vi;
  if(a->t==20) s->q=1;
  else s->q=0;
}
static void r002(pgs *s) { /* s > se */
  (void)s;
}
/* Issue #2 Pass 6: an adverb that follows a value is a postfix
   modifier on that value -- e.g. `f'`, `f[2]'`, `(f+g)'`. The lexer
   no longer glues adverbs onto names/lambdas, so the right-leaning
   juxt tree built by the grammar can have a chain of adverbs and
   plists in its right spine. Left-fold that spine so each element
   binds postfix to the previously-built value:

       juxt(a, juxt(',  juxt([3], juxt(', [4]))))
     ->
       juxt(juxt(juxt(juxt(a, '), [3]), '), [4])

   Only triggers when the immediate spine head is a 0x85 adverb;
   value-composition chains like `f g h` (juxt with non-adverb head)
   are left untouched so they keep their right-leaning, K-style
   "f@g@h" semantics. */
static int is_adverb_pn(pn *n) {
  return n && n->t==1 && 0x85==s(n->v);
}
/* A multi-bracket chain `[i][j]...` is built (in r013, replacing the old
   t==40 bundle) as a left-nested t==19 apply chain whose deepest a[0] is the
   not-yet-known head -- left NULL as a hole.  The head-attach fills the hole;
   once filled it is an ordinary nested t==19 that list19()/bc()/can_inline()
   already flatten, so t==40 is gone.  chain_bottom() returns the deepest t==19
   (the hole owner); is_headless_chain() tests for the unfilled hole. */
static pn *chain_bottom(pn *n){ while(n->a[0] && n->a[0]->t==19) n=n->a[0]; return n; }
static int is_headless_chain(pn *n){ return n && n->t==19 && chain_bottom(n)->a[0]==0; }
/* Prepend a new innermost bracket plist p to chain c (c is a single plist or a
   headless chain).  p becomes the bracket applied first (right after the head). */
static pn *chain_prepend(pgs *s, pn *p, pn *c){
  pn *inner=pnnewi(s,19,0,0,2,1,p->i,p->line);
  inner->a[0]=0; inner->a[1]=p;
  if(c->t==19){ chain_bottom(c)->a[0]=inner; return c; }
  pn *outer=pnnewi(s,19,0,0,2,1,p->i,p->line);
  outer->a[0]=inner; outer->a[1]=c;
  return outer;
}
/* Attach head h to a bracket argument b: a lone plist becomes t19(h, plist);
   a headless chain gets its hole filled (h[i][j] = ((h[i])[j])). */
static pn *attach_args(pgs *s, pn *h, pn *b){
  if(is_headless_chain(b)){ chain_bottom(b)->a[0]=h; return b; }
  pn *q=pnnewi(s,19,0,0,2,1,h->i,h->line);
  q->a[0]=h; q->a[1]=b;
  return q;
}
static int is_args_pn(pn *n) {
  return n && (n->t==4 || is_headless_chain(n)); /* plist or [][]... chain */
}
/* A noun the postfix fold can re-apply onto a bracketed result. */
static int is_value_pn(pn *n) {
  return n && (n->t==2 || n->t==6); /* noun atom/vector, or () klist */
}
/* Foldable postfix chain: every spine element is an adverb or plist, ending
   in an adverb/plist tail (the original pure case) -- OR an adverb/plist
   chain that *contains a bracket* and ends in a trailing value (e.g.
   f/[5;0] 0).  In the latter the bracket closes the adverb application and
   the trailing value re-applies to its result; left-folding makes pgreduce_
   case-7 do exactly that.  The "contains a bracket" guard keeps f/value and
   +/1 2 3 (adverb directly over a juxtaposed argument) on the old path. */
static int is_pure_postfix_chain(pn *b) {
  int lastargs=0; /* was the most recent spine element a bracket? */
  while(b && b->t==1 && b->v==0xff && b->m>=2 && b->a[0] && b->a[1]) {
    if(is_args_pn(b->a[0])) lastargs=1;
    else if(is_adverb_pn(b->a[0])) lastargs=0;
    else return 0;
    b=b->a[1];
  }
  if(!b) return 0;
  if(is_adverb_pn(b) || is_args_pn(b)) return 1;
  /* Trailing value: fold (re-apply) only when the element right before it is
     a bracket -- i.e. the adverb already took its bracket argument, so the
     value applies to the result (f/[5;0] 0).  If the preceding element is an
     adverb (dv[1 2 3]'1 2 3), the value is that adverb's own argument: leave it. */
  return lastargs && is_value_pn(b);
}
/* Peel one head element onto a as a juxt. We deliberately build all
   peels as 0xff juxts (rather than special-casing plists into t=19
   apply nodes); pgreduce_'s case 7 handles juxt-with-plist via the
   0x41/0x81 -> 0x44 packing path, which routes through r44/fapply
   correctly for our 0xda/0xd9-headed left side. */
static pn *postfix_peel(pgs *s, pn *a, pn *head) {
  /* A bare verb followed by a bracket group is a bracket CALL, exactly as
     outside a postfix chain: `+[1;]'` folds to adverb(+[1;]).  The juxt
     form left `+` a dyad next to a plist, which worked with nothing on its
     left but took an assignment target as its left operand -- `m:+[1;]'`
     (and `m:#[2;]'/`) looked m up and raised value (reference K: a
     projection, m 1 2 3 is 2 3 4).  Names and lambdas keep the juxt: r44
     applies them. */
  if(head && head->t==4 && a && a->t==1 && a->v!=0xff && 0x85!=s(a->v)
     && !a->a[0] && !a->a[1])
    return attach_args(s,a,head);
  pn *q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
  q->a[0]=a;
  q->a[1]=head;
  return q;
}
/* Peel one spine element.  A headless bracket chain (`[i][j]...`) bundles
   consecutive bracket groups; peel each separately so chained application
   binds left-to-right after an adverb wrap -- e.g. f/[i][j] is (f/[i])[j].
   Without the split the whole `[i][j]` would juxtapose onto the adverbed
   verb as one args plist, dropping all but the first group.  The chain nests
   innermost-bracket deepest, so collect bottom-up and peel in that order.
   A lone plist or adverb peels as itself. */
static pn *postfix_peel_el(pgs *s, pn *a, pn *head) {
  if(head && is_headless_chain(head)) {
    pn *stk[64]; int sp=0;
    for(pn *n=head; n->t==19 && sp<64; n=n->a[0]) { stk[sp++]=n->a[1]; if(!n->a[0]) break; }
    while(sp>0) a=postfix_peel(s,a,stk[--sp]);
    return a;
  }
  return postfix_peel(s,a,head);
}
/* The chain contains at least one adverb head somewhere down the
   right-spine.  Pure plist chains (`f[1][2]`) don't need restructure
   -- their right-leaning juxt already reduces correctly via the
   r44/fapply path -- but a chain that mixes plists and adverbs
   (`f[1]'`, `f[1]'[2]'`) does, so the trailing adverb lands on the
   partial-arg projection rather than on the inner args plist.  */
static int has_adverb_in_chain(pn *b) {
  while(b && b->t==1 && b->v==0xff && b->m>=2 && b->a[0] && b->a[1]) {
    if(is_adverb_pn(b->a[0])) return 1;
    b=b->a[1];
  }
  return is_adverb_pn(b);
}
/* Is this pn an adverb string that holds an over or scan -- `/` or `\`, the
   two that carry the do/while controller?  A bare each does not.  (This asked
   for the over/scan alone, so a builtin monad lost its controller as soon as
   another adverb followed: 2 abs\'x, where 2 abs\x worked.) */
static int is_overscan_pn(pn *n) {
  char *av;
  if(!is_adverb_pn(n)) return 0;
  if(T(n->v)!=-3 || !n(n->v)) return 0;
  av=(char*)px(n->v);
  return 0!=strpbrk(av,"/\\");
}
/* Does b -- a juxt chain -- apply a derived verb built with a bare `/` or `\`?
   That makes an open slot for a do/while controller on its left. */
static int has_overscan_in_chain(pn *b) {
  while(b && b->t==1 && b->v==0xff && b->m>=2 && b->a[0] && b->a[1]) {
    if(is_overscan_pn(b->a[0])) return 1;
    b=b->a[1];
  }
  return is_overscan_pn(b);
}

/* Does a statically-known head have a FIXED valence, so that a bracket call
   supplying fewer arguments than that valence yields a projection at run
   time?  True for builtins (0xc6/0xc7), predefined functions (0xc9-0xcb) and
   bracket projections (a 0xd9 whose valence is its hole count: `#[;][5]` is
   the projection #[5;], and `ssr[;"b";]["abc"]` re-projects).  A bare
   primitive, file verb, derived verb (+/), train or projected dyad (1+) is
   ambivalent: fe() applies it with whatever it is given.  A hole-less bracket
   call on a fixed-valence head that still counts as a verb is itself an
   under-supplied projection, hence fixed-valence too. */
static int known_verb_valence_pn(pn *a);
static int fixed_valence_head_pn(pn *a) {
  while(a && a->t==6 && a->m==1 && a->a[0]) a=a->a[0];
  if(!a) return 0;
  if(a->t==19) return known_verb_valence_pn(a)>0;
  if(a->t!=1) return 0;
  u64 sx=s(a->v);
  return 0xc6==sx || 0xc7==sx || 0xc9==sx || 0xca==sx || 0xcb==sx;
}

/* Return a statically-known callable's remaining valence, or zero when the
   expression is a noun whose value must be discovered at execution time.

   This is deliberately a parse-tree classification, not an ISF() test:
   names and lambdas are nouns even when they evaluate to functions.  Bare
   primitives/builtins/predefined functions/trains are verbs, and a bracket
   application of one remains a known verb only when it is a projection.
   The projection arithmetic mirrors val(0xd9). */
static int known_verb_valence_pn(pn *a) {
  if(!a) return 0;
  /* Parentheses group; they do not turn a recognized verb into a noun.
     A singleton group around a name/lambda still returns zero recursively. */
  if(a->t==6 && a->m==1 && a->a[0])
    return known_verb_valence_pn(a->a[0]);
  if(a->t==7) return 2;             /* train/composition */
  if(a->t==11) return 1;            /* statically projected dyad: 1+ */
  if(a->t==1) {
    if((a->m>0 && a->a[0]) || (a->m>1 && a->a[1])) return 0;
    if(0xc1==s(a->v)) return 2;      /* modified primitive, e.g. +/ */
    if(!s(a->v)) {
      /* Ordinary primitive verbs.  Exclude parser-only juxtaposition and
         assignment/control punctuation. */
      return a->v>0 && a->v<128 && a->v!=0xff && a->v!=':' ? 2 : 0;
    }
    K v=val(a->v);
    if(E(v)) { _k(v); return 0; }
    int n=ik(v);
    _k(v);
    return n>0?n:0;
  }
  if(a->t==19 && a->a[0] && a->a[1] && a->a[1]->t==4) {
    int n=known_verb_valence_pn(a->a[0]);
    if(!n) return 0;
    int bound=0,holes=0;
    pn *p=a->a[1];
    for(int i=0;i<p->m;i++) {
      pn *x=p->a[i];
      if(x && x->t==2 && !x->n) ++holes;
      else ++bound;
    }
    /* A hole-less bracket group is an APPLICATION unless the head has a
       fixed valence.  r44 hands f[x] to fe(f,0,x): a primitive, file verb,
       derived verb, train or projected dyad is ambivalent and simply applies
       there (#[e] is #e, +/[x] is the sum, 5:[x] is the display string), so
       the call node is a NOUN whose value only exists at run time.  Calling
       it a monadic verb here made r003_ compose it into a train: `#[e]#|p`
       applied the count 3 to `#|p` (a type error, indexing an atom) and
       `#[1 2 3]+[4]` built a train of two nouns that displayed as `34`.
       Only a builtin/predefined function or an existing projection has a
       fixed valence and projects when under-supplied (`bin[1 2 3]` is
       bin[1 2 3;], `#[;][5]` is #[5;]); those keep the arithmetic below. */
    if(!holes && !fixed_valence_head_pn(a->a[0])) return 0;
    int rem=n-bound;
    if(rem<holes) rem=holes;
    return rem>0?rem:0;
  }
  return 0;
}

/* Join two statically-known verb expressions into the parser's flat t==7
   train representation.  A projection may carry bracket children, and a
   singleton group may surround any known verb; neither makes it a noun. */
static pn *known_train_join(pgs *s, pn *a, pn *b) {
  while(a && a->t==6 && a->m==1 && a->a[0]
        && known_verb_valence_pn(a)>0) a=a->a[0];
  while(b && b->t==6 && b->m==1 && b->a[0]
        && known_verb_valence_pn(b)>0) b=b->a[0];
  if(b->t==7) {
    b->m++;
    b->a=xrealloc(b->a,b->m*sizeof(pn*));
    i(b->m-1,b->a[b->m-i-1]=b->a[b->m-i-2])
    b->a[0]=a;
    return b;
  }
  if(a->t==7) {
    a->m++;
    a->a=xrealloc(a->a,a->m*sizeof(pn*));
    a->a[a->m-1]=b;
    return a;
  }
  pn *q=pnnewi(s,7,0,0,2,1,a->i,a->line);
  q->a[0]=a;
  q->a[1]=b;
  return q;
}

/* These verbs also provide explicit function-value operand contexts.  In
   particular `+[1;],+[;2]` constructs a list of projections; the comma is
   not the next member of a train. */
static int projection_operand_verb(pn *a) {
  while(a && a->t==6 && a->m==1 && a->a[0]) a=a->a[0];
  if(a && a->t==7 && a->m) return projection_operand_verb(a->a[0]);
  return a && a->t==1 && !a->a[0]
    && (','==a->v || '@'==a->v || '.'==a->v || ':'==a->v);
}

static int known_projection_pn(pn *a) {
  while(a && a->t==6 && a->m==1 && a->a[0]) a=a->a[0];
  return a && a->t==19 && known_verb_valence_pn(a)>0;
}
/* `prime{x+1}\4` -- a monadic builtin left of an over/scan derived verb is the
   do/while CONTROLLER, exactly as a lambda (`{prime x}{x+1}\4`), a variable
   holding the same builtin (`c:prime; c{x+1}\4`) and the bracket spelling
   (`{x+1}\[prime;4]`) all already are.  ref.md: "do/while read the left
   argument to pick the mode when f is monadic: a non-negative int is do, a
   monadic predicate is while.  The infix and bracket spellings are the same."
   A lambda parses into the controller slot because it is a NOUN; a bare
   builtin is a VERB, so without this it became the outer monad and the derived
   verb reduced as a plain monadic `f\x` -- i.e. CONVERGE, which for a
   non-converging f is a silent infinite loop rather than an answer or an error.
   Only 0xc6 (BMONAD) qualifies: a dyad-capable verb takes an int/value on its
   left as its LEFT ARGUMENT, never as a loop count (doc/digraphs.md), so
   primitives (`#`, `-`), dyadic builtins and derived verbs (`|/`) still
   compose/apply here. */
static int is_ctlr_builtin(pn *a) {
  return a && a->t==1 && 0xc6==s(a->v) && !a->a[0] && !a->a[1];
}
/* Shape B: the spine ends in an infix verb that wrongly swallowed a bracket
   as its left operand.  r013 builds `f/[5;]@0` as `@([5;], 0)` because by the
   time the `]` reduces, `@` already holds its right operand `0` and an empty
   left, so the bracket gets bound there (the r013 "[0]:5" else branch).  But
   the bracket is really the adverbed value's argument: `(f/[5;]) @ 0`.  This
   re-associates -- fold (base . adverb/args spine . the swallowed bracket)
   into the closed application and make it the verb's left operand. */
static pn *postfix_reassoc_infix(pgs *s, pn *a, pn *b) {
  if(!has_adverb_in_chain(b)) return 0;
  pn *tail=b;
  while(tail && tail->t==1 && tail->v==0xff && tail->m>=2 && tail->a[0] && tail->a[1])
    tail=tail->a[1];
  /* tail must be a primitive infix verb: right operand set, left a bracket */
  if(!(tail && tail->t==1 && tail->v>0 && tail->v<256 && tail->m>=2
       && tail->a[0] && (tail->a[0]->t==4 || is_headless_chain(tail->a[0])) && tail->a[1]))
    return 0;
  /* the spine before the verb must be a pure adverb/args chain */
  for(pn *w=b; w!=tail; w=w->a[1])
    if(!(w->t==1 && w->v==0xff && w->m>=2 && w->a[0] && w->a[1]
         && (is_adverb_pn(w->a[0]) || is_args_pn(w->a[0])))) return 0;
  pn *plist=tail->a[0];
  pn *folded=a;
  for(pn *w=b; w!=tail; w=w->a[1]) folded=postfix_peel_el(s,folded,w->a[0]);
  folded=postfix_peel_el(s,folded,plist);
  tail->a[0]=folded;
  return tail;
}
static pn *postfix_restructure(pgs *s, pn *a, pn *b) {
  pn *rb=postfix_reassoc_infix(s,a,b);
  if(rb) return rb;
  /* Only restructure if the entire spine is adverbs and plists.
     If a verb/value appears mid-chain (e.g. `g'!5`), the chain is
     mixed and right-leaning semantics must be preserved. */
  if(!is_pure_postfix_chain(b)) return 0;
  /* And only if there's actually an adverb in the chain -- a pure
     plist chain (`f[1][2]`) is already correct under right-lean.
     This also drops the old "leading head must be adverb" check
     so plist-first chains like `f[1]'` left-fold too. */
  if(!has_adverb_in_chain(b)) return 0;
  while(b && b->t==1 && b->v==0xff && b->m>=2 && b->a[0] && b->a[1]) {
    a=postfix_peel_el(s,a,b->a[0]);
    b=b->a[1];
  }
  return postfix_peel_el(s,a,b);
}

/* A verb with no dyadic form: a builtin monad (abs) or a predefined one
   (gtime).  It cannot take a left argument, so an operand in front of it is
   never written into its left slot.

   With an argument after the verb the operand is juxtaposed with the result,
   {x*2} abs 3 is {x*2}(abs 3).  That was so for a literal or a name; an
   application waits in the verb's left slot for its head and stayed there:
   q[1] abs -3 dropped q[1] and gave 3, an undefined zz[1] abs -3 gave 3 with
   no value error, and w[] abs ran abs on w[].  A predefined monad dropped
   every left operand, {x*2} gtime 0 was gtime 0.

   With nothing after the verb the phrase is a train, and the operand is a
   MEMBER of it, applied to what the members after it return -- the train
   called on x gives what the same text gives with x written after it:
   ({x*2} abs floor) -1.2 is {x*2} abs floor -1.2, 4.0.  It was bound to abs
   as a left argument instead, a type error on every call.  The member is any
   value: a lambda, a function a name holds ((g abs)x is g abs x), a list,
   which indexes ((v abs) 1 is v abs 1).  It is closed in a group marked
   `member`; train_member_bc compiles that to a sub-program and rc5 evaluates
   it when the train is built, as it does the left operand of a 1+ (t847). */
static int monad_only_pn(pn *b) {
  return b && b->t==1 && !b->a[0] && (0xc6==s(b->v) || 0xc9==s(b->v));
}
/* a bare train whose head has no left slot open: a monad-only verb, a value
   member already standing there, a verb that already holds its left operand
   (1-), a bracket projection (-[1;]).  A value in front of such a train is a
   member of it.  Only a bare verb still waiting for its left operand takes
   the value (1+-); the others were written over all the same: w 1 - abs was
   the train w-abs, the 1 gone, and w -[1;] abs lost the projection and could
   not be applied (t849). */
static int train_head_no_left(pn *b) {
  pn *h;
  if(!b || b->t!=7 || b->grouped || !b->m) return 0;
  h=b->a[0];
  if(!h) return 0;
  if(h->t!=1 || h->a[0]) return 1;
  return monad_only_pn(h) && !h->a[1];
}
/* a juxtaposed with the expression b */
static pn *juxt_pn(pgs *s, pn *a, pn *b) {
  pn *q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
  q->a[0]=a;
  q->a[1]=b;
  return q;
}
/* the operand a as a member in front of the train b, or of the lone
   monad-only verb b */
static pn *train_prepend_value(pgs *s, pn *a, pn *b) {
  pn *g=a,*q;
  if(a->t!=6) { g=pnnewi(s,6,0,0,1,1,a->i,a->line); g->a[0]=a; }
  g->member=1;
  if(b->t==7) {
    b->m++;
    b->a=xrealloc(b->a,b->m*sizeof(pn*));
    i(b->m-1,b->a[b->m-i-1]=b->a[b->m-i-2])
    b->a[0]=g;
    return b;
  }
  q=pnnewi(s,7,0,0,2,1,a->i,a->line);
  q->a[0]=g;
  q->a[1]=b;
  return q;
}
/* a in front of the monad-only verb b: juxtaposed with b's result when b
   has its argument, a member of the train when it has none */
static pn *monad_juxt(pgs *s, pn *a, pn *b) {
  return b->a[1] ? juxt_pn(s,a,b) : train_prepend_value(s,a,b);
}

/* A verb with its left operand and nothing to its right is a projection (1+).
   r003_ tags the plain shapes t==11 itself.  The ones whose left operand is a
   bracket application -- f[1]+, (f[1])+, sin[1]+, (1 2 3[1]). -- kept t==1
   and compiled to a dyad token with one operand, a parse error at run time,
   where (f 1)+ and (f@1)+ gave 1+.  The left side of a t==11 is a noun leaf or
   a group, so close the application in a group: f[1]+ is (f[1])+ (t844).
   Plain primitives only: a named verb with one operand already projects,
   and : is an assignment with nothing to assign.  A primitive with its
   adverbs (+/, one token) is the same case: f[1]+/ is (f[1])+/, as 1+/ is.

   When a TRAIN follows the application the first verb of the train takes it
   the same way: f[1]+- is the train of (f[1])+ and -, as 1+- is the train of
   1+ and -.  That arrives as the application juxtaposed with the train, which
   applied a value to a train: a type error (t846).

   Returns the node to keep in b's place. */
static int trailing_verb_pn(pn *b) {
  if(!b || b->t!=1 || b->a[1]) return 0;
  if(0xc1==s(b->v)) return 1;
  return !s(b->v) && b->v!=58 && b->v!=0xff && b->v && strchr(P,(int)b->v);
}
static pn *trailing_dyad(pgs *s, pn *b) {
  pn *l,*q,*h,*tr;
  /* The brackets of an application wait in the left slot of the verb after
     them until their head arrives.  A monad-only verb has no use for what is
     there once it is an application: put it in front (q[1] abs 3).  A known
     verb on the left (ep[-]sqr x) is postfix_restructure_top's to move. */
  if(b->t==1 && (0xc6==s(b->v) || 0xc9==s(b->v)) && b->a[0]
     && b->a[0]->t!=4 && !is_headless_chain(b->a[0])
     && !known_verb_valence_pn(b->a[0])) {
    l=b->a[0];
    b->a[0]=0;
    return monad_juxt(s,l,b);
  }
  if(b->t==1 && b->v==0xff && b->a[0] && b->a[1] && b->a[1]->t==7 && !b->a[1]->grouped) {
    tr=b->a[1]; h=tr->m?tr->a[0]:0; l=b->a[0];
    if(l->t==4 || is_headless_chain(l)) return b;
    if(train_head_no_left(tr)) return train_prepend_value(s,l,tr);  /* q[1] abs floor */
    if(!h || !trailing_verb_pn(h) || h->a[0]) return b;
    q=pnnewi(s,6,0,0,1,1,l->i,l->line);
    q->a[0]=l;
    h->a[0]=q;
    h->t=11;
    return tr;
  }
  if(!trailing_verb_pn(b) || !b->a[0]) return b;
  l=b->a[0];
  if(l->t==4 || is_headless_chain(l)) return b;  /* a plist still waiting for its head */
  q=pnnewi(s,6,0,0,1,1,l->i,l->line);
  q->a[0]=l;
  b->a[0]=q;
  b->t=11;
  return b;
}

/* A group around an EXPRESSION, a verb node that has operands: (f 1), (1+2),
   (#x), (g').  In front of a train such a group is a value, the left operand
   of the train's first verb, as a literal is.  It was taken for a train
   member all the same: (f 1)+- a parse error, (1+2)+- the train ++- with both
   operands dropped.  A bare leaf and a known verb stay members, and so does
   an adverb with no verb, (\:), which is the parse error t795 pins. */
static int group_holds_expr_pn(pn *a) {
  pn *n=a->a[0];
  if(n->t!=1) return 0;
  if(!n->a[0] && !(n->m>1 && n->a[1])) return 0;
  if(known_verb_valence_pn(a)>0) return 0;
  if(n->v==0xff && n->a[0] && is_adverb_pn(n->a[0])) return 0;
  return 1;
}

static void r003_(pgs *s) { /* body of e > o ez (wrapped by r003) */
  pn *q;
  pn *b=s->V[s->vi--];
  pn *a=s->V[s->vi];
  if(!b) return;
  /* A singleton group around a statically-known callable, or a completed
     bracket projection literal, is a value boundary when that value is on
     the LEFT of another verb: `(<2+)+` and `+[;2]+` project just like their
     name-bound forms.  Retain only a marker for the parenthesized case at
     r012 rather than eagerly turning the group into a klist -- `(-%)[1;]`
     must still attach brackets to the train, and `(0[])0*` must retain its
     historical keeper shape.  A t==19 projection already carries its own
     syntactic boundary in the brackets, so recognize it directly here. */
  if(V(a) && (a->grouped || known_projection_pn(a))
     && known_verb_valence_pn(a)>0
     && ((b->t==1 && !b->a[0] && !b->a[1]) || b->t==7 || b->t==11)) {
    q=pnnewi(s,6,0,0,1,1,a->i,a->line);
    q->a[0]=a;
    a=q;
    s->V[s->vi]=a;
  }
  /* Postfix-restructure (immediate case): a=value, b=juxt(adverb, ...).
     Triggered by r003 calls that combine a value with a juxt whose
     leftmost spine element is an adverb. Other paths in r003 may
     also build this shape (e.g. line 2810 inserts an apply node into
     b->a[0]) -- those are handled by the same logic re-applied at
     each store via the maybe_postfix_store() helper below. */
  if(is_adverb_pn(b) && a && (V(a) || a->t==2 || a->t==6 || a->t==19)) {
    q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
    q->a[0]=a;
    q->a[1]=b;
    s->V[s->vi]=q;
    return;
  }
  /* Monadic builtin as a do/while controller -- see is_ctlr_builtin above.
     Wrap it in a one-element klist, i.e. rewrite `prime` to `(prime)`, which
     bc() emits as a 0x42 sub-program.  pgreduce_ REDUCES a 0x42 to a value
     instead of dispatching it as a verb, so the builtin lands in the
     controller slot exactly as a lambda or a name does -- and `(prime){x+1}\4`
     is already the working spelling, in every context, so this reuses a proven
     shape rather than inventing one.  (Re-tagging the leaf to a noun in place
     is not enough: the emitted token still carries subtype 0xc6, and case 0xc6
     in pgreduce_ decides "am I a value?" by testing that nothing is to its left
     on the operand stack -- which is false as soon as an assignment target or a
     dyad's left argument is parked there, so `a:prime{x+1}\4` applied prime to
     `a`.) */
  if(is_ctlr_builtin(a) && b->t==1 && b->v==0xff && b->m>=2 && b->a[0] && b->a[1]
     && has_overscan_in_chain(b)) {
    q=pnnewi(s,6,0,0,1,1,a->i,a->line);
    q->a[0]=a;
    a=q;
    s->V[s->vi]=a;
  }
  if(b->t==1 && b->v==0xff && b->m>=2 && b->a[0] && b->a[1]
     && (is_adverb_pn(b->a[0]) || is_args_pn(b->a[0]))
     && has_adverb_in_chain(b)
     && !is_adverb_pn(a)) {
    /* Skip when a is itself an adverb (`'[2]'` as a sub-expression):
       folding here would left-fold the inner chain before the real
       base value arrives, and the resulting left-folded juxt would
       break is_pure_postfix_chain at the outer fold (where `f`
       attaches).  Defer to the V(a) right-leaning juxt path below;
       postfix_restructure fires at the f-attached level instead. */
    q=postfix_restructure(s,a,b);
    if(q) { s->V[s->vi]=q; return; }
  }
  if(!a) return; /* postfix-restructure short-circuit may leave a NULL */
  if(a->t==2 && (b->t==4 || is_headless_chain(b))) {
    s->V[s->vi]=attach_args(s,a,b);
  }
  else if(a->t==2 && b->a[0] && (b->a[0]->t==4 || is_headless_chain(b->a[0]))) {
    b->a[0]=attach_args(s,a,b->a[0]);
    b=trailing_dyad(s,b);  /* f[1]+ */
    s->V[s->vi]=b;
  }
  else if(V(a) && (b->t==4 || is_headless_chain(b))
          && 0xd1!=s(a->v) && 0xd2!=s(a->v) && 0xd3!=s(a->v)
          && 36!=a->v && 0x85!=s(a->v)) { /* 3 2 12 36 16 = do while if $ av */
    s->V[s->vi]=attach_args(s,a,b);
  }
  else if(V(a) && V(b)) {
    if(0x85!=s(a->v) && !is_headless_chain(b) && b->a[0] && is_headless_chain(b->a[0])) {
      b->a[0]=attach_args(s,a,b->a[0]);
      s->V[s->vi]=b;
    }
    else if(0x85==s(a->v)) {
      q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else if(0x85==s(b->v)) {
      /* Issue #2 Pass 6: verb followed by adverb -- the lexer no
         longer slurps adverbs onto verb names, so the parser sees
         them as separate V nodes here.  Build a juxt(verb, adverb)
         so postfix-restructure and pgreduce_'s case 7 wrap into
         0xda(verb, av) on application. */
      q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else if(b->v==0xff && b->a[0] && b->a[0]->t==4) {
      q=pnnewi(s,19,0,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b->a[0];
      b->a[0]=q;
      s->V[s->vi]=b;
    }
    else if(0x85!=s(a->v)&&!is_headless_chain(b)&&b->a[0]&&(b->a[0]->t==4||is_headless_chain(b->a[0]))) { /* sqr[2]+sqr[3] */
      pn *ap=attach_args(s,a,b->a[0]);
      if(known_projection_pn(ap) && !b->a[1] && (0xc6==s(b->v) || 0xc9==s(b->v))) {
        /* a monad-only verb has no left slot for the projection to be the
           value of: +[1;]abs is the train, as +[1;]abs floor is */
        b->a[0]=0;
        s->V[s->vi]=known_train_join(s,ap,b);
        return;
      }
      if(known_projection_pn(ap) && !b->a[1]) {
        /* The bracket tail has already absorbed the following dyad, so
           `+[;2],` reaches this branch before `+[;2]` exists as a standalone
           node.  Finish that projection, then make it the dyad's left VALUE,
           matching `g:+[;2];g,` rather than treating it as a train member. */
        q=pnnewi(s,6,0,0,1,1,ap->i,ap->line);
        q->a[0]=ap;
        b->a[0]=q;
        b->t=11;
      }
      else { b->a[0]=ap; b=trailing_dyad(s,b); }  /* sin[1]+ */
      s->V[s->vi]=b;
    }
    /* Issue #2 Pass 6 cleanup: `a->t==7 && 0x85==s(b->v)` retired
       (post-pass-6 no path produces this shape -- the lexer emits
       adverbs as standalone 0x85 leaves which r003 wraps via the
       earlier `0x85==s(b->v)` branch and postfix-restructure). */
    else if(known_projection_pn(a)
            && known_verb_valence_pn(b)>0
            && !projection_operand_verb(b)) {
      /* A bracket projection of a known primitive/builtin/predefined verb is
         still a verb.  Compose it exactly like a primitive leaf; its bracket
         child records bound arguments, not an application result. */
      s->V[s->vi]=known_train_join(s,a,b);
    }
    else if(a->t==7 && 0xff==b->v && b->a[0] && 0x85==s(b->a[0]->v)) {
      q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else if(a->t==7 && b->t==11) { /* (|,)0, */
      a->m++;
      a->a=xrealloc(a->a,a->m*sizeof(pn*));
      a->a[a->m-1]=b;
      s->V[s->vi]=a;
    }
    else if(a->t==19 && known_verb_valence_pn(a)>0
            && !projection_operand_verb(b)
            && !(b->v==0xff && b->a[0] && is_adverb_pn(b->a[0]))) {
      /* b already has an operand, so this is outer(inner-expression), not a
         dyadic b with the projection as its left noun.  Isolate b from the
         flat value stack just as postfix_restructure_top does.
         Not when b is a postfix adverb chain on a (`(#[;2])'p`: the bare
         spelling folds `[;2]'p` first and never gets here); boxing the
         chain would strand the adverb without its head (a parse error).
         That shape falls through to the occupied-left-slot juxtaposition
         below and postfix_restructure_top folds it, as for the bare form. */
      pn *inner=pnnewi(s,6,0,0,1,1,b->i,b->line);
      inner->a[0]=b;
      q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=inner;
      s->V[s->vi]=q;
    }
    else if(!a->a[1]) {
      if(b->a[0]&&b->a[0]->t==4&&b->v!=0xff) { /* v[] higher precedence (except for juxtaposition) */
        a->a[1]=b->a[0];
        b->a[0]=a;
        s->V[s->vi]=b;
      }
      /* `in . ,1` == `.[in;,1]`.  A builtin DYAD has a known valence of 2, so
         composing it with a monadic `.` could only ever PROJECT (`in(.x)` ==
         `in[.x]`) -- the useful reading is dot-APPLY.  A builtin name lexes as
         a verb, though, so `.` saw no left operand and went monadic: `in . ,1`
         parsed as `in(. ,1)` -- value of an int vector -- a type error.
         Rewrite to the tree `.[in;,1]` already produces: a plist whose FIRST
         element is the builtin as a VALUE, applied through `.`.  (Building a
         dyad node with the verb token in its left-operand slot instead lets
         pgreduce's 0xc7 case treat it as an operator and eat the stack below
         it -- fine bare, broken under `s:mul . (2;3)` / `1+mul . (2;3)`.)
         0xc7 ONLY: an AMBIVALENT verb -- file verbs (`4:."1 2 3"`, `5:.()`),
         builtin monads (`bd .+(`a`b;1 2)`), predefined fns (`A dv .,`b,2`),
         primitives -- has a context-determined valence, so its composition
         with `.` is real and stays (`f:4:.` is a valence-2 value). */
      else if(b->v=='.' && b->a[1] && !b->a[0] && 0xc7==s(a->v)) {
        pn *args=pnnewi(s,4,0,0,2,1,a->i,a->line);   /* plist, as `[x;y]` */
        args->a[0]=b->a[1];   /* a plist holds its elements REVERSED (r017/r019: */
        args->a[1]=a;         /* a[0] is the LAST element, a[1] the first) */
        b->a[1]=0;
        s->V[s->vi]=attach_args(s,b,args);
      }
      else if(b->t==7 && a->v!=58 && b->v!=58  /* verb composition, no : */
             && 0xd1!=s(a->v) && 0xd2!=s(a->v) && 0xd3!=s(a->v)) {  /* no do while if */
        b->m++;
        b->a=xrealloc(b->a,b->m*sizeof(pn*));
        i(b->m-1,b->a[b->m-i-1]=b->a[b->m-i-2])
        b->a[0]=a;
        s->V[s->vi]=b;
      }
      else if(b->t==11 && a->v!=58 && b->v!=58  /* verb composition, no : */
             && 0xd1!=s(a->v) && 0xd2!=s(a->v) && 0xd3!=s(a->v)) {  /* no do while if */
        q=pnnewi(s,7,0,0,2,1,a->i,a->line);
        q->a[0]=a;
        q->a[1]=b;
        s->V[s->vi]=q;
      }
      else if(!b->a[0] && !b->a[1] && a->v!=58 && b->v!=58  /* verb composition, no : */
             && 0xd1!=s(a->v) && 0xd2!=s(a->v) && 0xd3!=s(a->v)  /* no do while if */
             && 0xd1!=s(b->v) && 0xd2!=s(b->v) && 0xd3!=s(b->v)) {  /* no do while if */
        q=pnnewi(s,7,0,0,2,1,a->i,a->line);
        q->a[0]=a;
        q->a[1]=b;
        s->V[s->vi]=q;
      }
      else if(b->v==58 && !b->a[0] && b->a[1] /* in:2 */
             && (0xc7==s(a->v) || 0xc6==s(a->v) || 0xc9==s(a->v) || 0xca==s(a->v) || 0xcb==s(a->v))) {
        b->a[0]=a;
        s->V[s->vi]=b;
      }
      else if(a->t==11 && b->v==0xff) {
        q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
        q->a[0]=a;
        q->a[1]=b;
        s->V[s->vi]=q;
      }
      else a->a[1]=b; /* 1+2*3 */
    }
    else if(b->a[0]) {
      /* a is complete (it has its right operand, or is a bracket call) and
         b's left slot is already taken -- a juxtaposition chain (`{y}5`, a
         postfix adverb chain) or a dyad with both operands (`1*3`).  The
         value in front juxtaposes, exactly as the bare spelling (which
         reduces the chain first) and a name do.  Writing a into that slot
         silently discarded the head: `(#[e]){y}5` lost the lambda and
         `(#[e])1+2` gave 5. */
      q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else if(monad_only_pn(b)) s->V[s->vi]=monad_juxt(s,a,b);  /* q[1] abs 3 */
    else { /* (1+2)*3 */
      b->a[0]=a;
      b=trailing_dyad(s,b);  /* (f[1])+ */
      s->V[s->vi]=b;
    }
  }
  else if(V(a)) {
    if(0x85==s(a->v)) {
      q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else if(a->a[1]) {
      q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else a->a[1]=b;
  }
  else if((a->t==2||a->t==6) && V(b)) {
    if(b->t==7 && a->t==6 && a->m==1 && a->a[0] && a->a[0]->t==1
       && !group_holds_expr_pn(a)) { /* =(,)(|)(|,)0, */
      b->m++;
      b->a=xrealloc(b->a,b->m*sizeof(pn*));
      i(b->m-1,b->a[b->m-i-1]=b->a[b->m-i-2])
      b->a[0]=a->a[0];
      s->V[s->vi]=b;
    }
    else if(b->v=='.' && b->a[1] && a->t==6 && a->m==1
            && a->a[0] && a->a[0]->t==1 && 0xcc==s(a->a[0]->v)) {
      b->a[0]=a->a[0];  /* (0:) . args */
      s->V[s->vi]=b;
    }
    else if(train_head_no_left(b)) s->V[s->vi]=train_prepend_value(s,a,b);  /* {x*2} abs floor */
    else if(b->t==7 && b->grouped) {
      /* Parens close the value (r012 marked the grouped train), so this is
         value JUXTAPOSITION, not train absorption: {x}(<2+) must mean what
         c:(<2+); {x} c means.  Wrap the train so bc emits it as a closed
         sub-program (the r003_ left-boundary wrap, mirrored), and join with
         a juxt node.  Bare trains below keep the historical dyadic reading
         ({x}<2+ binds {x} as <'s left argument, as in K3). */
      q=pnnewi(s,6,0,0,1,1,b->i,b->line);
      q->a[0]=b;
      pn *j=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      j->a[0]=a;
      j->a[1]=q;
      s->V[s->vi]=j;
    }
    else if(b->t==7 && b->a[0]) {   /* 1+- */
      b->a[0]->a[0]=a;
      b->a[0]->t=11;
      s->V[s->vi]=b;
    }
    else if(b->a[0]) {
      /* Issue #2 Pass 6 cleanup: `b->v==0x27|0xce|0x5c &&
         V(b->a[0])` branches retired -- these encoded "value-then-
         adverbed-verb" (e.g. `1+'`) by mutating b->v into the 256+/
         512+/1024+ space.  Post-pass-6 the adverb is a standalone
         leaf and composition happens via the postfix-restructure
         juxt path, so b->v never carries 0x27/0xce/0x5c here. */
      /* d[],1 (b->v != :).  A parenthesized group in front of a
         juxtaposition chain headed by its brackets takes them the same way
         (`(1+)[e] 5`, `(1 2 3)[1]{y}5`): a name reached the a->t==2 attach
         branch above, but a group fell to the plain juxtaposition below and
         left the plist dangling in the chain -- `(1+)[e]{y}5` gave 6, the
         plist never applied.  The juxt(group, plist) node is the shape
         `(x)[0]` already compiles to.  Not when an adverb follows in the
         chain: `(;{})[]'0` is the bracketed-adverb form a[]'x, which the
         evaluator recognizes from the unattached plist (t808/t809/t812).
         That form has ONE bracket group; a chain of them has no head to be
         recognized by and was a parse error, so it attaches whatever follows:
         (ff)[0][1]'p is ff[0][1]'p (t846). */
      if(b->a[0] && (b->a[0]->t==4||is_headless_chain(b->a[0])) && b->v!=58
         && (b->v!=0xff || (a->t==6 && (!has_adverb_in_chain(b)
                                        || is_headless_chain(b->a[0]))))) {
        if(is_headless_chain(b->a[0])) { b->a[0]=attach_args(s,a,b->a[0]); }
        else {
          q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
          q->a[0]=a;
          q->a[1]=b->a[0];
          b->a[0]=q;
        }
        b=trailing_dyad(s,b);  /* (1 2 3)[1]+ */
        s->V[s->vi]=b;
      }
      /* Not when b is a derived verb with nothing to its right -- a bracket
         application closed by an adverb, {x+y}[1]/ -- for then a is its left
         argument, as it is for the bare f/: 10 {x+y}[1]/ is 10({x+y}[1]/).
         Joining a to the application first made it (10 {x+y}[1])/, a noun
         applied to a function, and the held form a type error where
         10 {x+y}[1]/2 is 12 (t845). */
      else if(b->a[0] && b->a[0]->v==0xff
              && !(b->v==0xff && is_adverb_pn(b->a[1]))) {
        q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
        q->a[0]=a;
        q->a[1]=b->a[0];
        b->a[0]=q;
        s->V[s->vi]=b;
      }
      else {
        q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
        q->a[0]=a;
        q->a[1]=b;
        s->V[s->vi]=q;
      }
    }
    else {
      if(hasav(a)) {
        q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
        q->a[0]=a;
        q->a[1]=b;
        s->V[s->vi]=q;
      }
      else if(b->a[1]) {
        if(0xcc==s(b->v)) b->v = set_sx(b->v,0xcd); /* 0:x -> a 0:x */
        if(0xc6==s(b->v) || 0xc9==s(b->v)) {
          q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
          q->a[0]=a;
          q->a[1]=b;
          s->V[s->vi]=q;
        }
        else if(b->v=='.' && a->t==2) {
          b->a[0]=a;
          s->V[s->vi]=b;
        }
        else if(b->a[1]->t==4) {
          q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
          q->a[0]=a;
          q->a[1]=b;
          s->V[s->vi]=q;
        }
        else {
          b->a[0]=a;
          s->V[s->vi]=b;
        }
      }
      else if(0xce==s(b->v)) { /* x+: */
        b->a[0]=a;
        s->V[s->vi]=b;
      }
      else if(monad_only_pn(b)) s->V[s->vi]=train_prepend_value(s,a,b);  /* {x*2} abs */
      else {
        /* A literal lambda is no different from the same value reached
           through a name or singleton parentheses here.  The former
           dyad-juxt exception silently discarded terminal +, * and |. */
        b->a[0]=a;
        b->t=11;
        s->V[s->vi]=b;
      }
    }
  }
  else {
    q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
    q->a[0]=a;
    q->a[1]=b;
    s->V[s->vi]=q;
  }
}
/* Issue #2 Pass 6: r003 wrapper that runs the LR rule body and then
   applies postfix-restructure as a post-process. The result tree at
   s->V[s->vi] may be a juxt (built directly), or a juxt embedded
   inside a t==1 node (e.g. via line "b->a[0]=q; s->V[s->vi]=b"
   patterns). For each candidate sub-juxt found at the top of the
   tree whose right-spine starts with an adverb head, recursively
   left-fold it. */
static pn *postfix_restructure_top(pgs *s, pn *r) {
  if(!r) return r;
  /* A projection remains a verb when it is adjacent to another statically
     known verb.  Some reductions reach this post-pass as juxt(projection,
     train) rather than visiting r003_'s V(a)/V(b) train branch, so normalize
     the final shape here as well. */
  if(r->t==1 && r->v==0xff && r->m>=2 && r->a[0] && r->a[1]
     && known_projection_pn(r->a[0])
     && known_verb_valence_pn(r->a[1])>0
     && !projection_operand_verb(r->a[1]))
    return known_train_join(s,r->a[0],r->a[1]);
  /* An APPLICATION in front of a bare train is the left operand of the
     train's first verb, as a literal is: sin[1]+- and (f[1])+- are the train
     of (..)+ and -.  Some reductions build juxt(application, train) without
     passing a trailing_dyad site (a verb head, a parenthesised application). */
  if(r->t==1 && r->v==0xff && r->m>=2 && r->a[0] && r->a[1]
     && r->a[1]->t==7 && !r->a[1]->grouped
     && r->a[0]->t==19 && !is_headless_chain(r->a[0])
     && !known_verb_valence_pn(r->a[0]))
    return trailing_dyad(s,r);
  /* A postfix application can arrive with its syntactic left context already
     installed in a[0].  There are two reasons that value belongs outside:

       * it is a statically-known verb (`ep[-]+/'x`), so it cannot be the
         inner derived verb's left NOUN; or
       * the inner verb is a fixed monad (`f sqr'x`), so it has no left slot.

     For a known outer verb, put the inner application in a one-statement
     klist.  Besides representing the intended tree directly, that evaluation
     boundary matters to the RPN evaluator: an ambivalent inner verb must not
     see the outer verb parked on its value stack and consume it as a dyadic
     argument.  Names and lambdas remain nouns; parentheses preserve the class
     of the expression they group.  Runtime function values do not affect this
     parse-time decision. */
  if(r->t==1 && r->m>=2 && r->a[0] && r->a[1]) {
    u64 rs=s(r->v);
    int left_valence=known_verb_valence_pn(r->a[0]);
    int left_is_verb=left_valence>0;
    int modified=0,overscan=0;
    if(0xc1==rs) {
      char *mv=(char*)px(r->v);
      size_t mn=strlen(mv);
      modified=mn>1;
      overscan=mn>1 && ('/'==mv[mn-1] || '\\'==mv[mn-1]);
    }
    else {
      modified=has_adverb_in_chain(r->a[1]);
      overscan=has_overscan_in_chain(r->a[1]);
    }
    int fixed_monad=(0xc6==rs || 0xc9==rs)
                    && !overscan;
    int left_is_projection=known_projection_pn(r->a[0]);
    int left_is_postfix_base=0xff==r->v
      && (is_adverb_pn(r->a[1]) || is_args_pn(r->a[1])
          || (r->a[1]->t==1 && r->a[1]->v==0xff && r->a[1]->a[0]
              && (is_adverb_pn(r->a[1]->a[0])
                  || is_args_pn(r->a[1]->a[0]))));
    int left_is_controller=overscan && left_valence==1;
    /* Comma constructs function lists, @ and . explicitly apply a function
       value, and : supplies its own operand context; a projection is a noun
       in those slots. */
    int projection_is_operand=','==r->v || '@'==r->v || '.'==r->v || ':'==r->v;
    if(!left_is_postfix_base && !left_is_controller
       && ((left_is_projection && !projection_is_operand)
           || (modified && (left_is_verb || fixed_monad)))) {
      pn *left=r->a[0];
      r->a[0]=0;
      /* r003_ promotes monadic file 0: to its dyadic parser subtype as soon
         as it installs a left node.  A known verb was never that noun. */
      if(left_is_verb && 0xcd==rs) r->v=set_sx(r->v,0xcc);
      pn *q=pnnewi(s,1,0xff,0,2,1,left->i,left->line);
      q->a[0]=left;
      if(left_is_verb) {
        pn *inner=pnnewi(s,6,0,0,1,1,r->i,r->line);
        inner->a[0]=r;
        q->a[1]=inner;
      }
      else q->a[1]=r;
      return q;
    }
  }
  if(r->t==1 && r->v==0xff && r->m>=2 && r->a[0] && r->a[1]) {
    pn *b=r->a[1];
    if(b->t==1 && b->v==0xff && b->m>=2 && b->a[0] && b->a[1]
       && (is_adverb_pn(b->a[0]) || is_args_pn(b->a[0]))
       && has_adverb_in_chain(b)
       && !is_adverb_pn(r->a[0])) {
      /* Same defer rule as r003_'s pre-fold gate -- if the base
         is itself an adverb (`'[2]'` as a sub-expression), leave
         the right-leaning chain alone for the outer fold. */
      pn *q=postfix_restructure(s,r->a[0],b);
      if(q) return q;
    }
  }
  return r;
}
static void r003(pgs *s) { /* e > o ez */
  int vi0=s->vi;
  r003_(s);
  if(s->vi<=vi0 && s->V[s->vi]) {
    s->V[s->vi]=postfix_restructure_top(s,s->V[s->vi]);
  }
}
static void r004(pgs *s) { /* se > ';' */
  pn *a=s->V[s->vi];
  a->t=20;
}
static void r005(pgs *s) { /* se > '\n' */
  pn *a=s->V[s->vi];
  a->t=21;
}
static void r006(pgs *s) { /* o > N */
  pn *a=s->V[s->vi];
  a->t=2;
}
static void r007(pgs *s) { /* o > V */
  pn *a=s->V[s->vi];
  a->t=1;
  a->v=a->n;
  a->n=0;
}
static void r008(pgs *s) { /* o > klist */
  (void)s;
}
static void r009(pgs *s) { /* ez > */
  if(++s->vi==s->Vm) GROW();
  s->V[s->vi]=0;
}
static void r010(pgs *s) { /* ez > e */
  (void)s;
}
static void r011(pgs *s) { /* ez > plist */
  (void)s;
}
static void r012(pgs *s) { /* klist > '(' elist ')' */
  s->vi--;
  pn *a=s->V[s->vi--];
  if(!a) a=pnnew(s,5,0,0,2,1);
  else if(a->t==3) a->t=6;
  else if(a->t==7 && known_verb_valence_pn(a)>0) {
    /* Keep callability (`(-%)[1;]` still applies the train), while r003 uses
       this boundary when the grouped value is specifically on the left of a
       bare following verb (`(+*),` is a comma projection, not a longer
       train). */
    a->grouped=1;
  }
  a->i=s->V[s->vi]->i;
  a->line=s->V[s->vi]->line;
  s->V[s->vi]=a;
}
static void r013(pgs *s) { /* plist > '[' elist ']' pz */
  pn *b=s->V[s->vi--];
  s->vi--;
  pn *a=s->V[s->vi--];
  if(a) {
    a->i=s->V[s->vi]->i;
    a->line=s->V[s->vi]->line;
  }
  // []
  if(!a&&!b) {
    a=pnnewi(s,4,0,0,2,1,s->V[s->vi]->i,s->V[s->vi]->line);
    s->V[s->vi]=a;
    return;
  }
  // [a]
  if(a&&!b) {
    if(a->t==3) {
      a->t=4;
      s->V[s->vi]=a;
      return;
    }
    else {
      pn *q=pnnewi(s,4,0,0,2,1,a->i,a->line);
      q->a[0]=a;
      s->V[s->vi]=q;
      return;
    }
  }
  // [] b
  if(!a&&b) a=pnnewi(s,4,0,0,2,1,s->V[s->vi]->i,s->V[s->vi]->line);

  // elist -> plist
  if(a->t==3) a->t=4;
  else if(a->t!=4) {
    /* A single closed element -- a paren group (t6) or an apply node (t19) --
       reaches here un-wrapped, unlike a bare literal/juxt (r017 gives those a
       t3 elist, promoted just above). Without a trailing pz the "[a]" branch
       above wraps it into a 1-item plist; with a trailing pz it fell through
       to the juxt branches below and the pz was folded into the element,
       so `V[(2)]+1` parsed as `V[(2)+1]`. Wrap it into a plist here too. */
    pn *q=pnnewi(s,4,0,0,2,1,a->i,a->line);
    q->a[0]=a;
    a=q;
  }

  if(a->t==4&&b->t==4) { /* [][] */
    s->V[s->vi]=chain_prepend(s,a,b);
  }
  else if(a->t==4&&is_headless_chain(b)) { /* [] [][]... */
    s->V[s->vi]=chain_prepend(s,a,b);
  }
  /* (any verb, not only juxtaposition: a third bracket group before a dyad,
     x[0][1][0]+1, was left out of the chain and parsed as x[0] applied to the
     rest, a parse error where x[0][1]+1 and x[0][1][0] work) */
  else if(a->t==4&&b->a[0]&&is_headless_chain(b->a[0])&&b->t==1) { /* [] [][]...v */
    b->a[0]=chain_prepend(s,a,b->a[0]);
    s->V[s->vi]=b;
  }
  else if(a->t==4&&b->a[0]&&b->a[0]->t==4) { /* [] []v */
    b->a[0]=chain_prepend(s,a,b->a[0]);
    s->V[s->vi]=b;
  }
  /* Issue #2 Pass 6 cleanup: t=104 `[]'` retired -- the legacy
     special node for a bracketed apply followed by a single trailing
     adverb.  Post-pass-6 the adverb folds onto the apply via the
     standard postfix-restructure path before r013 sees it. */
  else if(b->t==1) { /* [0]:5 */
    if(b->v==0xff) {
      pn *q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else if(b->a[0]&&b->a[0]->v==0xff) {
      pn *q=pnnewi(s,1,0xff,0,2,1,b->a[0]->i,b->a[0]->line);
      q->a[0]=b->a[0];
      q->a[1]=a;
      b->a[0]=q;
      s->V[s->vi]=b;
    }
    else if(b->a[0]) {
      pn *q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else if(is_adverb_pn(b)) {
      /* Issue #2: `[args]'` -- the post-list pz is a solo adverb.
         The old branch stuffed the plist into b->a[0] (making the
         adverb the outer node with plist as inner), which gave the
         wrong reduce shape when an `f` arrives in r003_: the parse
         tree became f juxt adverb(plist) and bc() emitted [f, args,
         adverb, juxt] -- so case-7 saw (args, adverb) at the top
         of stack with f stranded one slot below.  Build juxt(plist,
         adverb) instead so r003_/postfix_restructure see the
         canonical adverb-in-chain shape and left-fold to
         juxt(juxt(f, plist), adverb).  Covers `f[1]'`, `f[1;2]'`,
         and chained variants like `f[1]'[2]'`. */
      pn *q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
      q->a[0]=a;
      q->a[1]=b;
      s->V[s->vi]=q;
    }
    else {
      b->a[0]=a;
      s->V[s->vi]=b;
    }
  }
  else {
    pn *q=pnnewi(s,1,0xff,0,2,1,a->i,a->line);
    q->a[0]=a;
    q->a[1]=b;
    s->V[s->vi]=q;
  }
}
static void r014(pgs *s) { /* pz > */
  if(++s->vi==s->Vm) GROW();
  s->V[s->vi]=0;
}
static void r015(pgs *s) { /* pz > e */
  (void)s;
}
static void r016(pgs *s) { /* pz > plist */
  (void)s;
}
static void r017(pgs *s) { /* elist > ee elistz */
  pn *b=s->V[s->vi--];
  pn *a=s->V[s->vi];
  if(!b) {
    if(a->t==2&&!a->n) a->t=3;
    else if(a->t==2 || a->t==1 || a->t==11) {
      /* t==11: a lone seeded partial dyad -- (5+), (2 3+), (5+/).  Left
         unwrapped, r012 has no t3 to promote and the parens EVAPORATE: the
         node re-enters r003_ as a bare partial dyad and eats the trailing
         argument ((5+)1 2 3 came back as `5+`, argument gone), while the
         name-bound form applied fine.  Wrapping makes it a closed
         1-element group like (2), whose reduce yields the 0xd0 value --
         the paren sibling of r013's single-closed-element fix below. */
      b=pnnewi(s,3,0,0,1,1,a->i,a->line);
      b->a[0]=a;
      s->V[s->vi]=b;
    }
    return;
  }
  if(b->m==2&&!b->a[1]) b->a[1]=a;
  else {
    b->a=xrealloc(b->a,sizeof(K*)*(b->m+1));
    b->a[b->m++]=a;
  }
  s->V[s->vi]=b;
}
static void r018(pgs *s) { /* elistz > */
  if(++s->vi==s->Vm) GROW();
  s->V[s->vi]=0;
}
static void r019(pgs *s) { /* elistz > se ee elistz */
  pn *c=s->V[s->vi--];
  pn *b=s->V[s->vi--];
  pn *a=s->V[s->vi];
  if(!c) {
    a->a[0]=b;
    a->t=3;
  }
  else {
    c->t=3;
    if(c->m==2&&!c->a[1]) c->a[1]=b;
    else {
      c->a=xrealloc(c->a,sizeof(K*)*(c->m+1));
      c->a[c->m++]=b;
    }
    s->V[s->vi]=c;
  }
}
static void r020(pgs *s) { /* ee > */
  if(++s->vi==s->Vm) GROW();
  s->V[s->vi]=pnnew(s,2,0,0,2,1);
}
static void r021(pgs *s) { /* ee > e */
  (void)s;
}

static void (*F[22])(pgs *s)={r000,r001,r002,r003,r004,r005,r006,r007,r008,r009,r010,r011,r012,r013,r014,r015,r016,r017,r018,r019,r020,r021};

pgs* pgnew(void) {
  pgs *s=xcalloc(1,sizeof(pgs));
  s->Sm=s->Rm=s->Vm=1024;
  s->tm=s->vm=1024;
  s->S=xmalloc(s->Sm*sizeof(int));
  s->R=xmalloc(s->Rm*sizeof(int));
  s->V=xmalloc(s->Vm*sizeof(pn*));
  s->t=xmalloc(s->tm*sizeof(int));
  s->v=xmalloc(s->vm*sizeof(pn*));
  /* initialize global node tracking array */
  s->all_nodes = 0;
  s->node_count = 0;
  s->node_max = 0;
  return s;
}
void pgfree(pgs *s) {
  if(s->p) xfree(s->p);
  if(s->S) xfree(s->S);
  if(s->R) xfree(s->R);
  if(s->V) xfree(s->V);
  if(s->t) xfree(s->t);
  if(s->v) xfree(s->v);

  /* free all tracked parse nodes */
  if(s->all_nodes) {
    i(s->node_count, pnfree(s->all_nodes[i]))
    xfree(s->all_nodes);
  }

  xfree(s);
}
K prnew(int n) {
  K z=tn(0,n);
  n(z)=0;
  return z;
}
void prfree(K x) {
  _k(x);
}
K pgparse(char *q, int load, K locals) {
  K z,*pz,*pv,e,values,index,line,stmt=0;
  int j,r,zo;
  u64 zn,zm=256;
  if(!q) return KERR_PARSE;
  /* The token table (pgs.tm/tc, p.h) is a 32-bit count grown by doubling, so
     it overflows past ~2^30 tokens; a source has <=1 token/char.  Reject a
     >=2^30-char source up front with a clean length error -- covers every lex
     entry point (REPL repl.c:216, load repl.c:346, lambda defs fn.c:243, the
     `.` verb v.c, watch exprs watch.c) instead of corrupting in the lexer. */
  if(strlen(q) >= ((u64)1<<30)) return KERR_LENGTH;
  pgs *s=pgnew();
  s->locals=locals;
  z=prnew(zm);
  pz=px(z);
  s->p=q;
  s->file=pfile;
  /* A negative frame base marks source reconstructed from a serialized
     definition.  Its relative lambda lines are real, but its file location is
     only an anchor, so printerror prints "+N from FILE:LINE" without adding N
     to the physical line.  Keep the process-global fileline itself ordinary:
     the lexer performs arithmetic on it while finding nested lambdas. */
  s->fileline=filevirtual?~fileline:fileline;
  s->valuesmax=256;
  s->ti=0;s->tc=0;s->si=-1;s->ri=-1;s->vi=-1;
  if(opencode) stmt=ksplit(q,"\r\n");
  else if(*q) {
    char q0=q[strlen(q)-1];
    q[strlen(q)-1]='}';
    stmt=ksplit(q,"\r\n");
    q[strlen(q)-1]=q0;
  }
  s->stmt=stmt;
  e=lex(s,load);
  if(e) goto cleanup;
  if(s->tc<1) { e=KERR_PARSE; goto cleanup; }
  while(1+s->ti<s->tc) {
    s->si=-1;s->ri=-1;s->vi=-1;
    zn=n(z);
    values=tn(0,s->valuesmax); n(values)=0;
    index=tn(1,s->valuesmax); n(index)=0;
    line=tn(1,s->valuesmax); n(line)=0;
    pz[zn]=tn(0,7);
    ((K*)px(pz[zn]))[0]=values;
    ((K*)px(pz[zn]))[1]=index;
    ((K*)px(pz[zn]))[2]=k_(stmt);
    ((K*)px(pz[zn]))[3]=line;
    ((K*)px(pz[zn]))[4]=tnv(3,strlen(s->file),xmemdup(s->file,1+strlen(s->file)));
    ((K*)px(pz[zn]))[5]=t(1,(u32)gline);
    ((K*)px(pz[zn]))[6]=t(1,(u32)s->fileline);
    n(z)++;
    s->values=values;
    s->index=index;
    s->line=line;
    s->S[++s->si]=T000; /* $a */
    for(;;) {
      if(s->S[s->si]==s->t[s->ti]) {
        if(++s->vi==s->Vm) GROW();
        s->V[s->vi]=s->v[s->ti++];
        --s->si;
      }
      else {
        if(s->S[s->si]>=LI) { e=KERR_PARSE; goto cleanup; }
        if(s->t[s->ti]>=LJ) { e=KERR_PARSE; goto cleanup; }
        r=LL[s->S[s->si--]][s->t[s->ti]];
        if(r==-1) { e=KERR_PARSE; goto cleanup; }
        s->R[++s->ri]=r;
        while(s->si+RC[r]+1>=s->Sm) GROW();
        s->S[++s->si]=-2; /* reduction marker */
        for(j=RC[r]-1;j>=0;j--) s->S[++s->si]=RT[r][j];
      }
      while(s->si>=0&&s->S[s->si]==-2) { (*F[s->R[s->ri--]])(s); --s->si; }
      if(s->si<0) { --s->vi; break; }
    }
    if(s->overflow) { e=KERR_STACK; goto cleanup; }  /* parse tree too deep (mark_lvalues) */
    if(s->q) { /* quiet? ; */
      s->q=0;
      /* check if s->values needs resizing before writing */
      if(n(s->values) >= (u64)s->valuesmax) {
        s->valuesmax<<=1;
        s->values=kresize(s->values,s->valuesmax);
        s->index=kresize(s->index,s->valuesmax);
        s->line=kresize(s->line,s->valuesmax);
        /* update the main array pointer since s->values changed */
        ((K*)px(pz[n(z)-1]))[0]=s->values;
        ((K*)px(pz[n(z)-1]))[1]=s->index;
        // stmt is skipped
        ((K*)px(pz[n(z)-1]))[3]=s->line;
      }
      pv=px(s->values);
      { u64 mk=n(s->values); int *pi=px(s->index), *pl=px(s->line);   /* the marker's index and line slots: those of the token before it (bc fills the others; an error reported at the marker read them uninitialised) */
        pi[mk]=mk?pi[mk-1]:0; pl[mk]=mk?pl[mk-1]:0; }
      pv[n(s->values)++]=t(6,st(0x83,0));
    }
    /* check main array resize after potentially adding quiet element */
    if(++zn==zm) {
      zo=zn;
      zm<<=1;
      z=kresize(z,zm);
      pz=px(z);
      n(z)=zo;
      s->values=((K*)px(pz[zo-1]))[0];
      s->index=((K*)px(pz[zo-1]))[1];
      // stmt is skipped
      s->line=((K*)px(pz[zo-1]))[3];
      s->valuesmax=256;
    }
  }
  _k(stmt);
  pgfree(s);
  return z;
cleanup:
  if(s->tc && stmt && n(stmt)>(u64)s->v[s->ti]->line) { /* lex error if s->tc==0 */
    K *pstmt=px(stmt);
    glinei=s->v[s->ti]->i;
    if(glinep) xfree(glinep);
    glinep=xstrdup(px(pstmt[s->v[s->ti]->line]));
  }
  _k(stmt); prfree(z); pgfree(s);
  return e;
}
