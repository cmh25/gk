#include "k.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dict.h"
#include "fn.h"
#include "io.h"
#include "b.h"
#include "fe.h"
#include "irecur.h"

static K vlookup(K x) {
  K r=scope_get(cs,x);
  return r?r:KERR_VALUE;
}

static inline K cp(K x) {
  if(x&&s(x)&&T(x)==0&&((ko*)(b(48)&x))->r) {
    K p=kcp(x); if(E(p)) { _k(x); return 0; }  /* 0 sentinel; callers map to null (cf. atcb). x is owned (dget returns k_), so free it on copy failure */
    _k(x); x=p;
  }
  return x;
}
K atcb(K a,K x) {
  K r=KERR_TYPE,e,*prk,*pxk,t,*pt;
  char **pxs,s[2];
  static i32 d=0;
  if(++d>maxr || (!(d&7)&&stack_low())) { --d; return KERR_STACK; }
  if(!a||!x) { --d; return KERR_TYPE; }
  if(4==ta&&!s(a)) { /* `d"a"  `f"x" */
    a=vlookup(a);
    if(4==a) {           /* undefined name: empty for `f"x", type error otherwise */
       if(3==tx) { --d; return tn(0,0); }
       else { --d; return KERR_TYPE; }
     }
    if(E(a)) { --d; return a; }  /* other vlookup errors (e.g. KERR_LENGTH) propagate */
    _k(a);
  }
  if(0x80==s(a)) { /* dict */
    if(s(x)) { --d; return KERR_TYPE; }
    switch(tx) {
    case  3: s[0]=ck(x); s[1]=0; r=cp(dget(a,sp(s))); if(!r) r=null; break;
    case -3: r=cp(dget(a,sp((char*)px(x)))); if(!r) r=null; break;
    case  4: r=cp(dget(a,sk(x))); if(!r) r=null; break;
    case -4: PRK(nx); PXS; i(nx,prk[i]=cp(dget(a,pxs[i]));if(!prk[i]) prk[i]=null; EC(prk[i])) break;
    case  6: r=dvals(a); break;
    case  0: PRK(nx); PXK; i(nx,prk[i]=atcb(a,pxk[i]);if(!prk[i]) prk[i]=null; EC(prk[i])) break;
    default: r=KERR_TYPE;
    }
    --d;
    return knorm(r);
  }
  else if(0xc3==s(a)) { /* 0xc4 retired in Pass 4 */
    t=tn(0,1); pt=px(t);
    pt[0]=k_(x);
    r=fne(k_(a),t,0);
  }
  else if(0xc0==s(a)) {
    u8 c=ck(a);
    i32 w=c%32;
    r=k(w,0,k_(x));
  }
  else if(0xc6==s(a)) { /* 0xc8 retired in Pass 4 -- now 0xd9 */
    r=builtin(a,0,k_(x));
  }
  else if(0xcc==s(a)||0xcd==s(a)) { /* file verbs (0:,1:,...): `@` applies x as
                                       one thing -- monadic, no spread. */
    r=builtin(a,0,k_(x));
  }
  else if(0xc5==s(a)) {
    r=fc(a,0,k_(x),"");
  }
  else if(0xdc==s(a)) { /* 2:-linked C function: monadic apply (x is one arg) */
    r=fe(k_(a),0,k_(x),"");
  }
  else if(0xda==s(a)) { /* (f;av) modified-verb wrapper, replaces 0xc1 */
    r=fe(k_(a),0,k_(x),"");
  }
  else if(0xd9==s(a)) { /* Issue #2 Pass 3b-3: (f;args) projection
                           wrapper -- route through fe() which peels
                           the wrapper via fapply. */
    r=fe(k_(a),0,k_(x),"");
  }
  else if(0xd0==s(a)||0xd7==s(a)) { /* fixed dyad (1+), seeded fold: x is its one
                                       argument.  f@x and @[f;]x were applied before
                                       they got here; the trap @[1+;5;:] and f@'x
                                       were not, and were a type error (t850). */
    r=fe(k_(a),0,k_(x),"");
  }
  //else r=k(13,k_(a),k_(x)); // symbol could have resolved to a primitive type
  --d;
  return r;
cleanup:
  --d;
  if(r) _k(r);
  return e;
}

K formatcb(K x) {
  K r=0;
  char *prc;
  switch(s(x)) {
  case 0x80: r=tn(3,5); prc=px(r); snprintf(prc,6,".(..)"); break;
  default: r=fivecolon(0,x);
  }
  return r;
}

extern K dot0(K a,K x);
K dotcb(K a,K x) {
  K r=0,e,t,*pr,*pt,v,*pv,x2,*px;
  char **pxs,b[2];
  static i32 d=0;
  if(++d>maxr || (!(d&7)&&stack_low())) { --d; return KERR_STACK; }

  if(0xcc==s(a)||0xcd==s(a)) {
    K args=(!s(x)&&T(x)==0)?st(0x81,k_(x)):k_(x);
    r=fe(k_(a),0,args,0);
    --d;
    return r;
  }
  if(s(x)) { --d; return KERR_TYPE; }

  /* apply-by-reference: a sym / char(-vec) left arg is resolved as a name.
     the `return 0` below is NOT an error to surface -- code 0 is a sentinel
     meaning "not a defined name", and the caller falls back to normal
     indexing.  do not "fix" these to return a2 / KERR_VALUE: it breaks
     `"abc" . 0`, `` `a`b`c . 0 ``, etc. (regression test t338). */
  if(4==ta&&!s(a)) {
    K a2=scope_get(cs,a);
    if(E(a2)) { --d; return 0; }
    else if(!s(a2)&&(4==T(a2)||3==T(a2)||-3==T(a2))) { --d; return a2; }
    else if(a2) {
      r=k(11,a2,k_(x)); // symbol could have resolved to a primitive type
      --d;
      return r;
    }
    else { --d; return a2; }
  }
  else if(3==ta&&!s(a)) {
    b[0]=ck(a); b[1]=0;
    K a2=scope_get(cs,t(4,sp(b)));
    if(E(a2)) { --d; return 0; }
    else if(!s(a2)&&(4==T(a2)||3==T(a2)||-3==T(a2))) { --d; return a2; }
    else if(a2) {
      r=k(11,a2,k_(x)); // symbol could have resolved to a primitive type
      --d;
      return r;
    }
    else { --d; return a2; }
  }
  else if(-3==ta&&!s(a)) {
    K a2=scope_get(cs,t(4,sp((char*)px(a))));
    if(E(a2)) { --d; return 0; }
    else if(!s(a2)&&(4==T(a2)||3==T(a2)||-3==T(a2))) { --d; return a2; }
    else if(a2) {
      r=k(11,a2,k_(x)); // symbol could have resolved to a primitive type
      --d;
      return r;
    }
    else { --d; return a2; }
  }

  if(0x80==s(a)) { /* dict */
    if(!s(x)&&!ax&&!nx&&tx) { --d; return k_(a); }
    switch(tx) {
    case  6: r=atcb(a,x); break;
    case  4:
      if(!strlen(sk(x))) { r=KERR_DOMAIN; break; }
      r=dget(a,sk(x));
      if(!r) r=null;
      break;
    case -4:
      PXS;
      t=k_(a);
      for(size_t i=0;i<nx;i++) {
        if(!*pxs[i]) { _k(t); r=KERR_DOMAIN; break; }
        if(t==null) { r=null; continue; }  /* under a key that is not there every key misses: nul `b is nul (t841) */
        if(0x80!=s(t)) { _k(t); r=KERR_RANK; break; }
        r=dget(t,pxs[i]);_k(t);
        if(!r) r=null;
        t=r;
      }
      break;
    case  0:
      px=px(x);
      if(nx>=1 && (px[0]==null || px[0]==inull)) {
        /* d[;i] - apply remaining indices to each value, return list */
        v=dvals(a);
        if(E(v)) { --d; return v; }
        pv=px(v);
        u64 n=n(v);
        r=tn(0,n); pr=px(r);
        for(u64 j=0;j<n;j++) {
          if(nx==1) pr[j]=k_(pv[j]);  /* d[;] -> copy values */
          else if(nx==2) pr[j]=k(13,k_(pv[j]),k_(px[1]));  /* d[;i] -> value@i */
          else {  /* d[;i;j;...] */
            x2=k(16,t(1,1),k_(x));
            if(E(x2)) { _k(v); --d; return x2; }
            pr[j]=k(11,k_(pv[j]),x2);
          }
          if(E(pr[j])) { e=pr[j]; _k(r); _k(v); --d; return e; }
        }
        _k(v);
      }
      else r=dot0(a,x);
      break;
    default: r=KERR_TYPE;
    }
    --d; return knorm(r);
  }
  else if(0xc3==s(a)) { /* 0xc4 retired in Pass 4 */
    switch(tx) {
    case  0: r=fne(k_(a),k_(x),0); break;
    case -1: case -2: case -3: case -4: case -8: case -9:
      t=kmix(x); if(E(t)) { --d; return t; }
      r=fne(k_(a),t,0);
      break;
    default: t=tn(0,1); pt=px(t); pt[0]=k_(x); r=fne(k_(a),t,0); break;
    }
  }
  else if(0xdc==s(a)) { /* 2:-linked C function applied with `.`: spread args */
    switch(tx) {
    case  0: r=linkcall(k_(a),k_(x)); break;
    case -1: case -2: case -3: case -4: case -8: case -9:
      t=kmix(x); if(E(t)) { --d; return t; }
      r=linkcall(k_(a),t);
      break;
    default: t=tn(0,1); pt=px(t); pt[0]=k_(x); r=linkcall(k_(a),t); break;
    }
  }
  else if(0xc0==s(a)) {
    u8 c=ck(a);
    i32 w=c%32;
    switch(tx) {
    case -1: case -2: case -3: case -4: case -8: case -9: case 0:
      t=kmix(x); if(E(t)) { --d; return t; }
      pt=px(t);
      switch(n(t)) {
      case 1: r=k(w,0,k_(pt[0])); break;
      case 2: r=k(w,k_(pt[0]),k_(pt[1])); break;
      /* 3/4-arg forms exist only for @ (at-amend), . (dot-amend) and
         triadic _ (slide) -- same dispatch as fe() for the named verbs */
      case 3:
        if(w==13) r=kamendi3(k_(pt[0]),k_(pt[1]),k_(pt[2]));
        else if(w==11) r=kamend3(k_(pt[0]),k_(pt[1]),k_(pt[2]));
        else if(w==16) r=kslide(k_(pt[1]),k_(pt[0]),k_(pt[2]),"");
        else r=KERR_VALENCE;
        break;
      case 4:
        if(w==13) r=kamendi4(k_(pt[0]),k_(pt[1]),k_(pt[2]),k_(pt[3]));
        else if(w==11) r=kamend4(k_(pt[0]),k_(pt[1]),k_(pt[2]),k_(pt[3]));
        else r=KERR_VALENCE;
        break;
      default: r=KERR_VALENCE;
      }
      _k(t);
      break;
    default: r=k(w,0,k_(x));
    }
  }
  else if(0xc6==s(a)) {
    r=builtin(a,0,k_(x));
  }
  else if(0xc7==s(a)||0xcc==s(a)||0xcd==s(a)) { /* 0xc8 retired in Pass 4 -- now 0xd9.
                            0xcc/0xcd are the file verbs (0:,1:,...): like a
                            builtin dyad, `.` spreads the arg list by valence. */
    switch(tx) {
    case -1: case -2: case -3: case -4: case -8: case -9: case 0:
      t=kmix(x); if(E(t)) { --d; return t; }
      pt=px(t);
      switch(n(t)) {
      case 1: r=builtin(a,0,k_(pt[0])); break;
      case 2: r=builtin(a,k_(pt[0]),k_(pt[1])); break;
      default: r=KERR_VALENCE;
      }
      _k(t);
      break;
    default: r=builtin(a,0,k_(x));
    }
  }
  else if(0xc5==s(a)) {
    switch(tx) {
    case -1: case -2: case -3: case -4: case -8: case -9: case 0:
      t=kmix(x); if(E(t)) { --d; return t; }
      pt=px(t);
      switch(n(t)) {
      case 1: r=fc(a,0,k_(pt[0]),""); break;
      case 2: r=fc(a,k_(pt[0]),k_(pt[1]),""); break;
      default: r=KERR_VALENCE;
      }
      _k(t);
      break;
    default: r=fc(a,0,k_(x),"");
    }
  }
  else if(0xda==s(a)) { /* (f;av) modified-verb wrapper, replaces 0xc1 */
    switch(tx) {
    case -1: case -2: case -3: case -4: case -8: case -9: case 0:
      t=kmix(x); if(E(t)) { --d; return t; }
      pt=px(t);
      switch(n(t)) {
      case 1: r=fe(k_(a),0,k_(pt[0]),""); break;
      case 2: r=fe(k_(a),k_(pt[0]),k_(pt[1]),""); break;
      default: r=KERR_VALENCE;
      }
      _k(t);
      break;
    default: r=fe(k_(a),0,k_(x),"");
    }
  }
  else if(0xd9==s(a)) { /* Issue #2 Pass 3b-3: (f;args) projection
                           wrapper -- fe() routes through fapply,
                           which peels and merges. */
    switch(tx) {
    case -1: case -2: case -3: case -4: case -8: case -9: case 0:
      t=kmix(x); if(E(t)) { --d; return t; }
      pt=px(t);
      switch(n(t)) {
      case 1: r=fe(k_(a),0,k_(pt[0]),""); break;
      case 2: r=fe(k_(a),k_(pt[0]),k_(pt[1]),""); break;
      default: r=KERR_VALENCE;
      }
      _k(t);
      break;
    default: r=fe(k_(a),0,k_(x),"");
    }
  }
  else if(0xd0==s(a)||0xd7==s(a)) { /* fixed dyad, seeded fold (10 f/): one argument */
    switch(tx) {
    case -1: case -2: case -3: case -4: case -8: case -9: case 0:
      t=kmix(x); if(E(t)) { --d; return t; }
      pt=px(t);
      switch(n(t)) {
      case 1: r=fe(k_(a),0,k_(pt[0]),""); break;
      default: r=KERR_VALENCE;
      }
      _k(t);
      break;
    default: r=fe(k_(a),0,k_(x),"");
    }
  }
  else r=KERR_TYPE;
  --d;
  return r;
}
K enumeratecb(K x) {
  K r=0,v;
  if(0x80==s(x)) r=dkeys(x);
  else if(!s(x)&&tx==4) {
    v=scope_get(ks,x); // ktree_get()
    if(0x80==s(v)) r=dkeys(v);
    else r=null;
    _k(v);
  }
  else r=KERR_TYPE;
  return r;
}
K valuecb(K x) {
  K r=0,e,q,*pr,*px,kk,v,*pv,*t,m;
  char *pxc,*h,**pk,**ts;
  K i;
  size_t n;
  int opencode0;
  if(0x80==s(x)) {
    px=px(x);
    v=px[2]; px[2]=null;
    /* hide the hash-index slot from the transpose, like the capacity above;
       the transpose copies, so trimming the count around it is safe */
    u64 n0=n(b(48)&x); if(n0>3) n(b(48)&x)=3;
    r=k(1,0,k_(b(48)&x));
    if(n0>3) n(b(48)&x)=n0;
    px[2]=v;
    return r;
  }
  if(s(x)) return KERR_TYPE;
  switch(tx) {
  case  3:
    h=xmalloc(3);
    h[0]=ck(x); h[1]='\n'; h[2]=0;
    opencode0=opencode; opencode=1;
    q=pgparse(h,0,0);
    opencode=opencode0;
    if(E(q)) r=q;
    else if(q) { r=pgreduce(q,0); prfree(q); }
    else r=KERR_PARSE;
    break;
  case  4:
    pxc=sk(x);
    n=strlen(pxc);
    /* Return a SNAPSHOT of the root, not the live object.  ktree is the
       destination of every global store, so a value that references it becomes
       a cycle the moment it is assigned -- the tree then holds the name that
       holds the tree, and the refcount GC can never reclaim it.  Reads hand out
       references and each capture site copies a shared container defensively,
       but the ADVERB result paths do not (measured: {d}'1#0 shares where ,d and
       (d;9) copy), so the live root could be captured by any of
       '  \  ''  '/  /'  \'  @'  -- 43 forms.  Copying here makes that
       unrepresentable at one site instead of at every present and future adverb.
       Two alternatives were measured and rejected: giving ktree a refcount so
       the generic "copy if shared" tests stop skipping it BREAKS ktree amend
       (t257 -- amend's CoW then copies the tree and writes are lost), and adding
       the capture rule to the adverb paths left the seeded-scan forms leaking.
       Amending the whole tree is already KERR_RESERVED, so nothing needs the
       live object.  Cost: O(workspace), paid only by `. `` -- a request for a
       snapshot of everything.  See t/t774. */
    if(!n) { r=kcp(ktree); break; }
    h=xmalloc(n+2);
    i(n,h[i]=pxc[i]) h[n]='\n'; h[n+1]=0;
    opencode0=opencode; opencode=1;
    q=pgparse(h,0,0);
    opencode=opencode0;
    if(E(q)) r=q;
    else if(q) { r=pgreduce(q,0); prfree(q); }
    else r=KERR_PARSE;
    break;
  case -3:
    /* The lexer's token table (pgs.tm) is a 32-bit count that grows by
       doubling, so it overflows past ~2^30 tokens; a source has <=1 token per
       char, so reject a >=2^30-char program string up front with a clean
       length error instead of corrupting/aborting deep in the lexer. */
    if(nx>=((u64)1<<30)) return KERR_LENGTH;
    pxc=px(x);
    h=xcalloc(1,nx+2);
    i(nx,h[i]=pxc[i]) h[nx]='\n'; h[nx+1]=0;
    opencode0=opencode; opencode=1;
    q=pgparse(h,0,0);
    opencode=opencode0;
    if(E(q)) r=q;
    else if(q) {
      r=pgreduce(q,0); prfree(q);
    }
    else r=KERR_PARSE;
    break;
  case  0:
    px=px(x);
    if(nx==2 && ISF(px[0])) {
      return k(11,k_(px[0]),k_(px[1]));
    }
    if(nx==2 && !s(px[0]) &&
       (T(px[0])==4 || T(px[0])==-3 || T(px[0])==3)) {
      if(T(px[0])==4) {
        K a=scope_get(cs,px[0]);
        if(E(a)) return KERR_VALUE;
        else if(!s(a)&&(4==T(a)||3==T(a)||-3==T(a))) return a;
        return k(11,a,k_(px[1]));
      }
      else if(T(px[0])==-3) {
        K a=scope_get(cs,t(4,sp((char*)px(px[0]))));
        if(E(a)) return KERR_VALUE;
        else if(!s(a)&&(4==T(a)||3==T(a)||-3==T(a))) return a;
        return k(11,a,k_(px[1]));
      }
      else if(T(px[0])==3) {
        char b[2];
        b[0]=ck(px[0]); b[1]=0;
        K a=scope_get(cs,t(4,sp(b)));
        if(E(a)) return KERR_VALUE;
        else if(!s(a)&&(4==T(a)||3==T(a)||-3==T(a))) return a;
        return k(11,a,k_(px[1]));
      }
    }
    int recur=1;
    i(nx,if(s(px[i])||(-3!=T(px[i])&&0!=T(px[i]))){recur=0;break;})
    for(u64 i=0;i<nx;++i) {
      if(s(px[i])||(0!=T(px[i])&&-4!=T(px[i]))) { /* dict? */
        if(recur) { /* .("10";"11") */
          //r=irecur1(valuecb,x); /* ref count issues due to k() freeing args, but valuecb doesn't */
          r=tn(0,nx); pr=px(r);
          for(i64 i=nx-1;i>=0;--i) {
            pr[i]=valuecb(px[i]);
            if(E(pr[i])) { e=pr[i]; _k(r); return e; }
          }
          return r;
        }
        return KERR_RANK;
      }
    }
    i(nx,if(2!=n(px[i])&&3!=n(px[i])) return KERR_LENGTH)
    if(nx>DICTMAX) return KERR_WSFULL; /* a dict holds at most DICTMAX keys (see dset) */
    r=st(0x80,tn(0,4));
    if(nx<DMAX) { kk=tn(4,DMAX); v=tn(0,DMAX); m=t(1,DMAX); }
    else { kk=tn(4,nx); v=tn(0,nx); m=t(1,nx); }
    n(kk)=nx;
    n(v)=nx;
    pr=px(r);
    pk=(char**)px(kk);
    pv=px(v);
    pr[0]=kk;
    pr[1]=v;
    pr[2]=m;
    pr[3]=null; /* hash-index slot (dict.c) */
    for(i=0;i<nx;i++) {
      if(!s(px[i])&&0==T(px[i])) {
        t=px(px[i]);
        if(3==n(px[i])&&(!t[2]||s(t[2])||6!=T(t[2]))) { _k(r); return KERR_TYPE; }
        if(s(t[0])||4!=T(t[0])) { _k(r); return KERR_TYPE; }
        if(!dkeyok(sk(t[0]))) { _k(r); return KERR_DOMAIN; } /* `"a b", `a.b, ` : not a name (dict.c) */
        pk[i]=sk(t[0]);
        pv[i]=k_(t[1]);
      }
      else if(-4==T(px[i])) {
        ts=px(px[i]);
        if(2!=(n(px[i]))) { _k(r); return KERR_VALENCE; }
        if(!dkeyok(ts[0])) { _k(r); return KERR_DOMAIN; }
        pk[i]=ts[0];
        pv[i]=t(4,ts[1]);
      }
      else { _k(r); return KERR_TYPE; }
    }
    break;
  default: r=KERR_TYPE;
  }
  return r;
}

static K form2w(char *t, i32 w, i32 z) {
  K r=0;
  i64 l;        /* 64-bit: see the twin in k.core/v.c -- an i32 strlen went
                   negative past 2^31 and turned the pad branch into a heap
                   overflow.  This copy is fed by formatcb(), so it needs a
                   value whose PRINTED form exceeds 2GB rather than a 2GB
                   char vector, but the arithmetic is identical. */
  i32 m;
  char *prc;
  if(w==INT32_MIN) return KERR_DOMAIN; /* abs(INT32_MIN) is UB */
  l=(i64)strlen(t); m=abs(w);
  if(m>l) {                       /* pad to width m */
    i64 pad=(i64)m-l;
    PRC(m);
    if(w<0)      { memcpy(prc,t,(size_t)l); memset(prc+l,' ',(size_t)pad); }
    else if(w>0) { memset(prc,' ',(size_t)pad); memcpy(prc+pad,t,(size_t)l); }
  } else if(m<l) {                /* truncate to width m */
    PRC(m);
    if(z) { i(m,*prc++='*') *prc=0; }
    else if(w<0) memcpy(prc,t,(size_t)m);          /* keep the head */
    else         memcpy(prc,t+(l-m),(size_t)m);    /* keep the tail */
  }
  else { PRC(l); memcpy(prc,t,(size_t)l); }        /* m==l: exact fit */
  return r;
}
K formcb(K a, K x) {
  K r=0,*prk,t,p;
  i32 *pai;
  /* Issue #2 Pass 3b-5 / Pass 4: 0xd9 (f;args) projection joins
     0xc3 as a callable for $-format.  0xc4 retired. */
  if((s(a)==0xc3||s(a)==0xd9)&&!s(x)) {
    switch(tx) {
    case -3: r=fnnew(px(x)); break;
    case  0: r=irecur2(formcb,a,x); break;
    default: r=KERR_TYPE; break;
    }
  }
  else if(!s(a)&&s(x)) {
    switch(ta) {
    case  1:
      if(ik(a)==INT32_MIN) return KERR_DOMAIN; /* abs(INT32_MIN) is UB; also consistent w/ASAN build */
      VSIZE(llabs((i64)ik(a)));   /* a WIDTH, not a length: -0I gives
                                      llabs==INT32_MAX and must stay rejected (t654) */
      switch(s(x)) {
      case 0x80:
      case 0xc3:
      /* 0xc4 retired in Pass 4 */
      case 0xd9: t=formatcb(x); r=form2w(px(t),ik(a),1); _k(t); break;
      default: r=KERR_TYPE;
      } break;
    case -1:
      switch(s(x)) {
      case 0x80:
      case 0xc3:
      /* 0xc4 retired in Pass 4 */
      case 0xd9:
        PAI;
        i(na,if(pai[i]==INT32_MIN)return KERR_DOMAIN; VSIZE(llabs((i64)pai[i])))  /* widths */
        PRK(na);
        i(na,t=formatcb(x); p=form2w(px(t),pai[i],1); _k(t); prk[i]=p)
        break;
      default: r=KERR_TYPE;
      } break;
    default: r=KERR_TYPE;
    }
  }
  else r=KERR_TYPE;
  return r;
}

i32 vstcb(K x) {
  return VST(x);
}

K enlistcb(K x) {
  K r,*prk,t;
  if(!VST(x)) return KERR_TYPE;
  t=kcp(x); if(E(t)) return t;
  PRK(1);
  *prk=t;
  return r;
}
