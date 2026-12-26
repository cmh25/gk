#include "lex.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include "fn.h"
#include "h.h"
int bi_lookup(char *nm, u64 *sub); /* b.c: interned builtin name -> int-index */

#ifdef _WIN32
#define strtok_r strtok_s
#endif

static char *P=":+-*%&|<>=~.!@?#_^,$'/\\";
static char *p,*p0,*p1;
static int line;
static int64_t iii;  /* lex in 64-bit space, clamp to 32-bit at end */
static int nzi;      /* last int/long literal was a negative zero ("-0"/"-0j") */
static int sent;     /* last int literal was a sentinel: 3 = "0I", 4 = "-0I" (0N rides
                        the nl[] state-1 path).  Lets an unsuffixed infinity adopt an
                        i64 vector's width (0I 2j -> 0Ij 2j), as the doc promises. */
static double ddd;   /* last int literal's value as a double, from its own text:
                        digits via xstrtod (2147483647 stays 2147483647.0), sentinel
                        spellings as nan/inf.  Float promotion reads this, so a digit
                        that lands on a sentinel bit pattern is not transmuted. */
static double fff;
static float eee;    /* float32 (e suffix) literal value */

static void push(pgs *s, int tt, K tv) {
  if(s->tc==s->tm) {
    s->tm<<=1;
    s->t=xrealloc(s->t,s->tm*sizeof(int));
    s->vm<<=1;
    s->v=xrealloc(s->v,s->vm*sizeof(pn*));
  }
  s->t[s->tc]=tt;
  s->v[s->tc++]=pnnewi(s,0,0,tv,2,0,p1-p0,line);
  s->lt=tt;
  s->ll=0xc3==s(tv);
}

static int gn_(void) {
  char c,*q=p,*ep=0;  /* ep: position of an exponent 'e' (for f32-suffix backtrack) */
  int s=0;
  int sente=0;        /* mantissa is a float sentinel (0n/0i/-0i): its 'e' is the
                         f32 suffix, never an exponent -- a NaN/inf has none, so
                         `0ne+5` must lex as 0ne then + 5, not 0n^(e+5). */
  nzi=0; sent=0;
  while(1) {
    switch(s) {
    case 0:
      if(!*p) s=10;
      else if(*p=='0') s=1;
      else if(isdigit((unsigned char)*p)) s=4;
      else if(*p=='-') s=5;
      else if(*p=='.') s=7;
      else s=10;
      break;
    case 1:
      if(!*p) s=11;
      else if(*p=='n'||*p=='i') s=2;
      else if(*p=='N'||*p=='I') s=3;
      else if(*p=='e'||*p=='E') s=8;
      else if(*p=='.') s=6;
      else if(isdigit((unsigned char)*p)) s=4;
      else if(*p=='j') s=13;  /* 0j */
      else s=11;
      break;
    case 2: if(*p=='e'||*p=='E') { sente=1; s=8; } else s=12; break;  /* 0ne/0ie/-0ie -> f32 */
    case 3: if(*p=='j') s=13; else s=11; break;  /* 0Nj/0Ij/-0Ij */
    case 4:
      if(!*p) s=11;
      else if(isdigit((unsigned char)*p)) s=4;
      else if(*p=='e'||*p=='E') s=8;
      else if(*p=='.') s=6;
      else if(*p=='j') s=13;  /* 1j */
      else s=11;
      break;
    case 5:
      if(!*p) s=10;
      else if(*p=='0') s=1;
      else if(isdigit((unsigned char)*p)) s=4;
      else if(*p=='.') s=7;
      else s=10;
      break;
    case 6:
      if(!*p) s=12;
      else if(isdigit((unsigned char)*p)) s=9;
      else if(*p=='e'||*p=='E') s=8;
      else s=12;
      break;
    case 7: if(*p&&isdigit((unsigned char)*p)) s=9; else s=10; break;
    case 8: {
      /* exponent: 'e' then digits, or 'e' then a sign *followed by a digit*.
         A sign not followed by a digit (e.g. 2.0e+'x) means 'e' is the f32
         suffix and the sign is a separate operator token. */
      /* ...but a lone `0` glued to a sentinel letter (n/i/N/I) is the START of
         a sentinel (0n/0i/0N/0I, incl. 0ne/0ie), not an exponent digit -- the
         sentinel wins, so `5.0e+0ne` lexes as 5.0e + 0ne, not 5.0e+0 then a
         dangling `ne`.  Only a SINGLE `0` triggers this: a multi-digit run
         (10, 00, 05) has a digit at d[1], not a sentinel letter, so no valid
         number literal (`5.0e+10n` stays `5.0e+10` + `n`) changes. */
      char *d = (*p=='+'||*p=='-') ? p+1 : p;   /* first exponent-digit slot */
      int lone0sent = d[0]=='0' && (d[1]=='n'||d[1]=='i'||d[1]=='N'||d[1]=='I');
      if(!sente&&!lone0sent&&*p&&(isdigit((unsigned char)*p)||((*p=='-'||*p=='+')&&isdigit((unsigned char)p[1])))) { ep=p-1; s=9; break; }
      /* 'e' not followed by exponent digits => float32 suffix; the 'e' is at
         p-1, the mantissa/sentinel token is q..p-1 (mirrors 0N/0I handling) */
      if(p==q+1) return 0;
      c=*(p-1); *(p-1)=0;  /* cut the suffix 'e'; mantissa = q .. p-1 */
      /* valid f32: a float sentinel (0ne/0ie/-0ie via xstrtod) or a mantissa
         with a decimal point / exponent (1.0e, 1.5e10e). */
      if(!strcmp(q,"0n")||!strcmp(q,"0i")||!strcmp(q,"-0i")||strpbrk(q,".eE")) {
        eee=(float)xstrtod(q); *(p-1)=c; return 5;
      }
      /* bare integer + e (e.g. 1e): not an f32 literal.  Lex just the integer
         and leave 'e' as a separate token, so 1e errors like 1a (undefined e). */
      iii=strtoll(q,NULL,10);
      *(p-1)=c;  /* restore 'e' */
      p--;       /* next token starts at the 'e' */
      return 1;
    }
    case 9:
      if(!*p) s=12;
      else if(isdigit((unsigned char)*p)) s=9;
      else if(*p=='e'||*p=='E') s=8;
      /* A '.' after exponent digits can't be part of a (integral) exponent.
         If the mantissa before the exponent 'e' had a decimal point, that 'e'
         was really the float32 suffix: backtrack, emit q..ep as f32, and leave
         the sign/digits as separate tokens.  So 1.0e+2.0e -> 1.0e + 2.0e,
         while plain scientific (1.0e+2, 6.022e23) is unaffected. */
      else if(*p=='.' && ep && memchr(q,'.',ep-q)) {
        c=*ep; *ep=0; eee=(float)xstrtod(q); *ep=c; p=ep+1; return 5;
      }
      else s=12;
      break;
    case 10: return 0; /* error */
    case 11: /* int */
      if(p==q) return 0;
      c=*--p; *p=0;
      /* handle special int literals 0N, 0I, -0N, -0I */
      if(!strcmp(q,"0N")||!strcmp(q,"-0N")) { iii=INT32_MIN; ddd=NAN; *p=c; return 3; }  /* 3 = null int literal */
      else if(!strcmp(q,"0I")) { iii=INT32_MAX; ddd=INFINITY; sent=3; }
      else if(!strcmp(q,"-0I")) { iii=INT32_MIN+1; ddd=-INFINITY; sent=4; }
      else { iii=strtoll(q,NULL,10); if(INT64_MIN==iii) iii=INT64_MIN+1; ddd=xstrtod(q); nzi=(0==iii&&'-'==*q); }  /* 64-bit,
                no clamp beyond strtoll's - defer to gn().  INT64_MIN (exact or
                strtoll saturation) becomes -0Ij, never 0Nj: the null pattern is
                reserved for the 0N spelling, as the i32 clamps also guarantee */
      *p=c;
      return 1;
    case 12: /* float */
      if(p==q) return 0;
      c=*--p; *p=0;
      fff=xstrtod(q);
      *p=c;
      return 2;
    case 13: /* long (j suffix); 64-bit, no clamp */
      if(p==q) return 0;
      c=*--p; *p=0;  /* p now at the 'j'; token is q..p */
      if(!strcmp(q,"0N")||!strcmp(q,"-0N")) iii=J_NULL;
      else if(!strcmp(q,"0I")) iii=J_INF;
      else if(!strcmp(q,"-0I")) iii=J_NINF;
      else { iii=strtoll(q,NULL,10); if(INT64_MIN==iii) iii=INT64_MIN+1; }
                                     /* no nzi: `j` types the token a long, and
                                        longs have no signed zero -- -0j promotes
                                        to +0.0, as (-0j)+0.0 does.  INT64_MIN
                                        saturates to -0Ij, never 0Nj (see the
                                        unsuffixed branch above) */
      *p=c;  /* restore 'j' */
      ++p;   /* consume it -- unlike the int terminator, 'j' is part of the literal */
      return 4;
    }
    ++p;
  }
  return 0;
}

#define S2(x) ((x)[0]&&(x)[1])
#define S3(x) ((x)[0]&&(x)[1]&&(x)[2])
#define S4(x) ((x)[0]&&(x)[1]&&(x)[2]&&(x)[3])
static int gn(pgs *pgs) {
  int r0,r,i;
  char *p_lit=p;  /* start of the literal, for the error caret */
  int fl=0;       /* saw a float token (bare decimal / exponent / `e` / 0n / 0i) */
  int64_t *iv=0;  /* collect in 64-bit space */
  double *dv=0;   /* dv[i]: iv[i]'s value from its own text (ddd) -- what the token
                     means in a float vector.  Not stored for `j` tokens: any `j`
                     sets lng, and the lng promotion path never reads dv. */
  char *nl=0;     /* nl[i]: 1 = iv[i] was a 0N/-0N literal, 2 = an untyped `-0`.
                     `-0` has no type of its own, so it takes the vector's: 0 in
                     an int/long vector, -0.0 in a float one.  State 2 rides here
                     until the int->double promotion below consumes it.  A `-0j`
                     is explicitly a long and never reaches state 2. */
  int ic=0,fc=0,imm=1,fm=1,lng=0,e32=0;  /* lng: any `j`; e32: any `e` (f32) */
  double *fv=0;
  char *q;
  r0=gn_();
  if(*p&&isblank((unsigned char)*p)) {
    q=p;
    while(*p&&isblank((unsigned char)*p))++p;
    if((*p&&isdigit((unsigned char)*p))||(S2(p)&&(*p=='.'||*p=='-')&&isdigit((unsigned char)p[1]))) { /* convert to vector */
      if(r0==1||r0==4) { if(r0==4) lng=1; imm<<=1; iv=xrealloc(iv,imm*sizeof(int64_t)); dv=xrealloc(dv?dv:0,imm*sizeof(double)); nl=xrealloc(nl?nl:0,imm); nl[ic]=nzi?2:sent; dv[ic]=r0==1?ddd:0; iv[ic++]=iii; }
      else if(r0==2) { fl=1; fm<<=1; fv=xrealloc(fv,fm*sizeof(double)); fv[fc++]=fff; }
      else if(r0==5) { fl=1; e32=1; fm<<=1; fv=xrealloc(fv,fm*sizeof(double)); fv[fc++]=eee; }
      else if(r0==3) { imm<<=1; iv=xrealloc(iv,imm*sizeof(int64_t)); dv=xrealloc(dv?dv:0,imm*sizeof(double)); nl=xrealloc(nl?nl:0,imm); nl[ic]=1; dv[ic]=NAN; iv[ic++]=INT32_MIN; }
    }
    p=q;
    if(iv) {
      while(*p&&isblank((unsigned char)*p)) {
        q=p;
        while(*p&&isblank((unsigned char)*p))++p;
        r=gn_();
        if(r==1||r==4) {
          if(r==4) lng=1;
          if(ic==imm) { imm<<=1; iv=xrealloc(iv,imm*sizeof(int64_t)); dv=xrealloc(dv,imm*sizeof(double)); nl=xrealloc(nl,imm); }
          nl[ic]=nzi?2:sent; dv[ic]=r==1?ddd:0; iv[ic++]=iii;
        }
        else if(r==3) {
          if(ic==imm) { imm<<=1; iv=xrealloc(iv,imm*sizeof(int64_t)); dv=xrealloc(dv,imm*sizeof(double)); nl=xrealloc(nl,imm); }
          nl[ic]=1; dv[ic]=NAN; iv[ic++]=INT32_MIN;
        }
        else if(r==2||r==5) {
          fl=1;
          fm=imm;
          fv=xrealloc(fv,fm*sizeof(double));
          for(i=0;i<ic;i++) {
            /* promote by spelling, not bit pattern: digits keep their text value
               (2147483647 1 2 3.0 is 2147483647.0 ...), sentinel spellings their
               meaning (0N -> nan, 0I/-0I -> +-inf, -0 -> -0.0) -- all via dv */
            if(nl && 2==nl[i]) fv[fc++]=-0.0;   /* `-0 1.0` is -0.0 1.0 */
            else if(lng) fv[fc++]=fj(iv[i]);  /* long sentinels via fj; values cast */
            else fv[fc++]=dv[i];
          }
          xfree(iv); iv=0; ic=0; if(dv) { xfree(dv); dv=0; } if(nl) { xfree(nl); nl=0; }
          if(fc==fm) { fm<<=1; fv=xrealloc(fv,fm*sizeof(double)); }
          if(r==5) { fv[fc++]=eee; e32=1; } else { fv[fc++]=fff; }
          break;
        }
        else { p=q; break; }
      }
    }
    if(fv) {
      while(*p&&isblank((unsigned char)*p)) {
        q=p;
        while(*p&&isblank((unsigned char)*p))++p;
        r=gn_();
        if(r==1) {
          /* promote by spelling: ddd is the token's text value (digits), or
             +-inf for 0I/-0I, -0.0 for -0; a 0N here arrives as r==3 below */
          if(fc==fm) { fm<<=1; fv=xrealloc(fv,fm*sizeof(double)); }
          fv[fc++]=nzi?-0.0:ddd;
        }
        else if(r==4) {  /* long token after a float token: rejected below */
          lng=1;
          if(fc==fm) { fm<<=1; fv=xrealloc(fv,fm*sizeof(double)); }
          fv[fc++]=fj(iii);
        }
        else if(r==2) {
          fl=1;
          if(fc==fm) { fm<<=1; fv=xrealloc(fv,fm*sizeof(double)); }
          fv[fc++]=fff;
        }
        else if(r==5) {  /* float32 token in a float vector */
          fl=1;
          if(fc==fm) { fm<<=1; fv=xrealloc(fv,fm*sizeof(double)); }
          fv[fc++]=eee; e32=1;
        }
        else if(r==3) {
          /* 0N/-0N in float vector -> NAN (same as 0n) */
          if(fc==fm) { fm<<=1; fv=xrealloc(fv,fm*sizeof(double)); }
          fv[fc++]=NAN;
        }
        else { p=q; break; }
      }
    }
  }
  /* An unsuffixed token has no type of its own and takes the vector's -- which
     is why `1 2 3j` is a long vector and `1.0 2 3.0e` is real.  A `j` suffix is
     not a shape but an assertion, and no float vector can hold a long, so
     mixing one with any float token is a parse error, not a promotion.  Write
     `(1j;2.0)` for a mixed list.  (`e` may sit anywhere: an f32 vector's plain
     decimals simply narrow, as `1.2e 3.0` and `1.0 2 3.0e` both do.) */
  if(lng && fl) {
    if(iv) xfree(iv);
    if(dv) xfree(dv);
    if(nl) xfree(nl);
    if(fv) xfree(fv);
    p=p_lit;   /* caret at the start of the literal */
    return 0;
  }
  if(ic && lng) {
    /* long vector: no clamp; 0N -> J_NULL, 0I/-0I -> J_INF/J_NINF (sentinels
       adopt the vector's width, like the plain ints do) */
    K x=tn(8,ic);
    i64 *pj=px(x);
    for(i=0;i<ic;i++) {
      if(nl && 1==nl[i]) pj[i]=J_NULL;       /* state 2 (-0) is just 0 here */
      else if(nl && 3==nl[i]) pj[i]=J_INF;
      else if(nl && 4==nl[i]) pj[i]=J_NINF;
      else pj[i]=iv[i];
    }
    push(pgs,T014,x);
  }
  else if(ic) {
    K x=tn(1,ic);
    int *pi=px(x);
    /* clamp int64 to int32 here; underflow -> -0I, 0N literal preserved */
    for(i=0;i<ic;i++) {
      if(nl && 1==nl[i]) pi[i]=INT32_MIN;   /* state 2 (-0) falls through: int 0 */
      else if(iv[i]>INT32_MAX) pi[i]=INT32_MAX;
      else if(iv[i]<=INT32_MIN) pi[i]=INT32_MIN+1;  /* underflow -> -0I */
      else pi[i]=(int)iv[i];
    }
    push(pgs,T014,x);
  }
  else if(fc) {
    if(e32) {  /* float32 vector: any e-suffix makes the literal real, narrowing
                  plain-decimal / scientific f64 elements to f32 (1.0 2.0e ->
                  real, like 1 2.0e).  lng can't be set here -- j+float above. */
      K x=tn(9,fc);
      float *pe=px(x);
      i(fc,pe[i]=(float)fv[i])
      push(pgs,T014,x);
    } else {
      K x=tn(2,fc);
      double *pf=px(x);
      i(fc,pf[i]=fv[i])
      push(pgs,T014,x);
    }
  }
  else if(r0==1) {
    /* scalar int - clamp; underflow -> -0I */
    int v;
    if(iii>INT32_MAX) v=INT32_MAX;
    else if(iii<=INT32_MIN) v=INT32_MIN+1;
    else v=(int)iii;
    push(pgs,T014,t(1,(u32)v));
  }
  else if(r0==4) push(pgs,T014,tj(iii));  /* scalar long - no clamp */
  else if(r0==3) push(pgs,T014,t(1,(u32)INT32_MIN));  /* 0N / -0N literal */
  else if(r0==2) push(pgs,T014,t2(fff));
  else if(r0==5) push(pgs,T014,te(eee));  /* scalar float32 */
  if(iv) xfree(iv);
  if(dv) xfree(dv);
  if(nl) xfree(nl);
  if(fv) xfree(fv);
  return r0;
}

static int reserved(pgs *pgs, char *p, char *q) {
  if(S3(p)&&!strcmp(p,"nul")) {
    push(pgs,T014,null);
    if((q=strpbrk(q,"'/\\"))) /* nul\0 0 */
      push(pgs,T015,t(-3,st(0x85,tnv(3,strlen(q),xmemdup(q,1+strlen(q))))));
    return 1;
  }
  /* everything else comes from kreserved_val (k.c): int-index builtins
     (0xc6/0xc7 via the b.c BMONAD/BDYAD tables), do/while/if (0xd1-0xd3) and
     the k.core fns (0xc9/0xca/0xcb).  nul is handled above -- it is a noun
     (T014) with legacy adverb splitting, not a verb token. */
  { K v=kreserved_val(p); if(v) { push(pgs,T015,v); return 1; } }
  return 0;
}

extern K dir_(K x);
static int gname(pgs *pgs) {
  char c,*q=p,*q0="";
  int s=*p=='.';
  while(1) {
    if(!*p) break;
    if(!s) { if(isalpha((unsigned char)*p)) { ++p; s=1; } else break; }
    /* a dot joins the name only when a letter follows (a.b is a path).  any
       other dot is left for lex(): the verb, or the point of a number.  with
       the dot taken unconditionally, `a.` was a name that scope lookup quietly
       resolved to `a`, so f.'t ran as f't instead of f .'t (t834). */
    else { if(isalnum((unsigned char)*p)) ++p; else if(*p=='.' && isalpha((unsigned char)p[1])) { ++p; s=0; } else break; }
  }
  if(*p) { c=*p; *p=0; q0=sp(q); *p=c; }
  /* Issue #2 Pass 6: name no longer slurps trailing adverbs --
     they emit as standalone 0x85 tokens via the regular adverb
     branch in lex(), and the parser's postfix-restructure folds
     them onto the value at AST level. */
  if(*p) { c=*p; *p=0; q=sp(q); *p=c; }
  else { q=sp(q); }
  if(pgs->locals) {
    K *plocals=px(pgs->locals);
    i(n(pgs->locals),if(q==sk(plocals[i])){push(pgs,T014,t(1,st(0x40,(u32)i)));return 1;})
  }
  /* a name immediately followed by `:` is an assignment target -- emit it as a
     plain name (even builtins/predefined like draw, gtime) rather than
     resolving it to its verb token.  scope_set then decides at eval time:
     kreserved() names raise a reserved error (at the right location, only when
     run); other names assign normally.  Doing this in the lexer-error path
     instead breaks multiline function definitions and mislocates the caret. */
  if(*p==':') { push(pgs,T014,t(4,st(0x40,q))); return 1; }
  if(!reserved(pgs,sp(q0),q)) {
    push(pgs,T014,t(4,st(0x40,q)));
  }
  return 1;
}

static char *ss;
/* a bare symbol is a backtick and the spelling of a name: segments joined by
   single dots, with an optional leading dot (`a `a.b `.k.a).  as in gname, a
   dot joins only when a letter follows it.  any other dot ends the symbol and
   is left for lex(), so `f.'t is `f .'t and `a. is the projection `a . (t834).
   every other text is spelled quoted: `"a." `"a.1" `".".  the printer's vname
   (k.c) is the other side of this rule (t829). */
static int gsym_(void) {
  char *q,c,s=0;
  if(*p!='`') return 0;
  q=++p;
  while(1) {
    switch(s) {
    case 0:
      if(!*p) return 0;
      if(*p=='"') { ++q; s=2; }
      else if(isalpha((unsigned char)*p)||(*p=='.'&&isalpha((unsigned char)p[1]))) s=3;
      else s=1;
      break;
    case 1:
      if(p==q) return 0;
      c=*--p; *p=0;
      ss=xunesc(q);
      *p=c;
      return 1;
    case 2:
      if(!*p) return 0;
      if(*p=='\\') { ++p; if(!*p) return 0; }
      else if(*p=='"') {
        c=*p; *p=0;
        ss=xunesc(q);
        *p++=c;
        return 1;
      }
      break;
    case 3:
      if(!*p) return 0;
      if(*p=='.') { if(!isalpha((unsigned char)p[1])) s=1; }
      else if(!isalnum((unsigned char)*p)) s=1;
      break;
    }
    ++p;
  }
  return 1;
}

static int gsym(pgs *pgs) {
  int r;
  char *q,**sv=0,**pus;
  size_t sc=0,sm=1;
  K u;
  r=gsym_();
  // scan past spaces to see if there's another symbol,
  // but the problem is its possible to scan right up to a /comment, which has to be
  // preceeded by a space. hence the q=p/p=q stuff.
  q=p;
  while(*p&&isblank((unsigned char)*p))++p;
  if(*p=='`') {
    if(r==1) {
      sm<<=1;
      sv=xrealloc(sv,sm*sizeof(char*));
      sv[sc++]=sp(ss);
      xfree(ss);
    }
    else return r;
    while(*p&&*p=='`') {
      q=p;
      r=gsym_();
      if(r==1) {
        if(sc==sm) { sm<<=1; sv=xrealloc(sv,sm*sizeof(char*)); }
        sv[sc++]=sp(ss);
        xfree(ss);
      }
      else { p=q; break; }
      q=p;
      while(*p&&isblank((unsigned char)*p))++p;
      if(*p!='`') { p=q; break; }
    }
  }
  else { p=q; }
  if(sv) {
    if(sc==1) push(pgs,T014,t(4,sv[0]));
    else {
      u=tn(4,sc);
      pus=px(u);
      i(sc,*pus++=sv[i])
      push(pgs,T014,u);
    }
  }
  else if(r==1) { push(pgs,T014,t(4,sp(ss))); xfree(ss); }
  if(sv) xfree(sv);
  return r;
}

static int gc(pgs *pgs) {
  char s=0;
  int j=0,n;
  u8 o=0;
  K a;
  char *pac;
  n=32;
  ss=xmalloc(n);
  ++p;
  while(1) {
    if(!*p) { xfree(ss); return 0; }
    if(j>=n-1) { n<<=1; ss=xrealloc(ss,n); }
    switch(s) {
    case 0:
      if(*p=='"') s=10;
      else if(*p=='\\') s=1;
      else ss[j++]=*p;
      break;
    case 1: /* escape */
      if(*p=='b') { ss[j++]='\b'; s=0; }
      else if(*p=='t') { ss[j++]='\t'; s=0; }
      else if(*p=='n') { ss[j++]='\n'; s=0; }
      else if(*p=='r') { ss[j++]='\r'; s=0; }
      else if(*p=='"') { ss[j++]='\"'; s=0; }
      else if(*p=='\\') { ss[j++]='\\'; s=0; }
      else if(isdigit((unsigned char)*p)&&*p<='7') { o=*p-'0'; s=2; } /* octal */
      else { ss[j++]=*p; s=0; }
      break;
    case 2: /* octal */
      if(isdigit((unsigned char)*p)&&*p<='7') { o*=8; o+=*p-'0'; s=3; }
      else if(*p=='\\') { ss[j++]=o; s=1; }
      else if(*p=='"') { ss[j++]=o; s=10; }
      else { ss[j++]=o; ss[j++]=*p; s=0; }
      break;
    case 3: /* octal */
      if(isdigit((unsigned char)*p)&&*p<='7') { o*=8; o+=*p-'0'; ss[j++]=o; s=0; }
      else if(*p=='\\') { ss[j++]=o; s=1; }
      else if(*p=='"') { ss[j++]=o; s=10; }
      else { ss[j++]=o; ss[j++]=*p; s=0; }
      break;
    case 10: /* accept */
      if(j==1) push(pgs,T014,t(3,(u8)ss[0]));
      else {
        a=tn(3,j);
        pac=px(a);
        i(na,*pac++=ss[i])
        push(pgs,T014,a);
      }
      xfree(ss);
      return 1;
    default: xfree(ss); return 0; /* error */
    }
    ++p;
    if(!*p) { xfree(ss); return 0; }
  }
  xfree(ss);
  return 1;
}

static int gf(pgs *pgs) {
  char *q,c,s=0,first=1;
  K f;
  int fc=0;
  int gline00=gline;
  int startline=line;
  gline=fileline;
  q=p;
  while(1) {
     /* skip comments (but not once we've decided to accept -- otherwise
        a `/` immediately after `}` in `{...} / comment` would gobble the
        rest of the line before case 2 can null-terminate q at the space) */
    if(s!=2) {
      if(first && *p=='/') { ++p; while(*p&&*p!='\n') ++p; continue; }
      if(*p== ' ' && p[1] && p[1]=='/') { p+=2; while(*p&&*p!='\n') ++p; continue; }
      /* `/` right after an opener ( [ { is prefix-position (no left operand) -> comment */
      if(p>q && (p[-1]=='('||p[-1]=='['||p[-1]=='{') && *p=='/') { ++p; while(*p&&*p!='\n') ++p; continue; }
    }
    first=0;

    switch(s) {
    case 0:
      if(!*p) return 0;
      if(*p=='\n') { ++line; first=1; }
      if(*p=='"') { p=xeqs(p); --p; }
      /* Issue #2 Pass 6: lambda no longer slurps trailing adverbs --
         standalone 0x85 tokens from the regular adverb branch are
         folded onto the lambda by the parser's postfix-restructure. */
      else if(*p=='}'&&fc==1) s=2;
      else if(*p=='}') fc--;
      else if(*p=='{') fc++;
      break;
    case 2: /* accept */
      c=*p; *p=0;
      /* TODO: make this better
         fnnew() > fnd() > pgparse() > lex()
         p,p0,p1,line get stepped on. backup/restore for now
      */
      char *p_=p;
      char *p0_=p0;
      char *p1_=p1;
      int line_=line;
      int fileline0=fileline;
      if(!filevirtual) fileline+=startline;
      f=fnnew(q);
      p=p_; p0=p0_; p1=p1_; line=line_;
      fileline=fileline0;
      if(E(f)) return 0;
      gline=gline00;
      push(pgs,T014,f);
      *p=c;
      return 1;
    }
    ++p;
  }
  gline=gline00;
  return 1;
}

static int gback(pgs *pgs, int load) {
  char c,*q,*puc;
  K u;
  size_t n;
  if(*p=='\r') ++p;
  if(!opencode) return 0;
  if(S2(p)&&p[1]=='\\') {
    if(load==2) { /* \l file */
      push(pgs,T012,0);
      *p=0;
    }
    else {
      p+=2;
      push(pgs,T015,254);
      push(pgs,T014,null); /* zero */
      push(pgs,T013,0);
      *p=0;
    }
  }
  else if((S2(p)&&strchr("\r\n",p[1]))||(*p&&!p[1])) {
    if(load) {
      push(pgs,T012,0);
      if(*p) ++p;
      *p=0;
    }
    else {
      help(0);
      ++p;
    }
  }
  else if(S2(p)&&strchr("0+'_.:-`?",p[1])) {
    help(p[1]);
    p+=2;
  }
  else if(S3(p)&&p[1]=='t'&&p[2]==' ') {
    p+=2;
    push(pgs,T015,253);
    push(pgs,T014,t(1,1));
    push(pgs,T012,0);
  }
  else if(S3(p)&&p[1]=='l'&&p[2]&&strchr(" \n\t",p[2])) {
    push(pgs,T015,252);
    p+=2;
    if(*p) {
      while(*p&&isblank((unsigned char)*p))++p;
      q=p;
      while(*p&&*p!='\n')++p;
      if(*p) {
        c=*p; *p=0;
        if((n=strlen(q))) {
          u=tn(3,n);
          puc=px(u);
          i(n,*puc++=q[i])
          push(pgs,T014,u);
        }
        else push(pgs,T014,0);
        *p=c;
      }
    }
  }
  else if(S3(p)&&p[1]=='p'&&p[2]&&strchr(" \n\t",p[2])) {
    push(pgs,T015,251);
    p+=2;
    if(*p) {
      while(*p&&isblank((unsigned char)*p))++p;
      q=p;
      if(*p&&isdigit((unsigned char)*p)) {
        while(*p&&isdigit((unsigned char)*p))++p;
        if(*p&&!strchr(" \n\t/",*p)) return -1;   /* junk after the digits */
        if(*p) {
          c=*p; *p=0;
          int prec=xatoi(q);
          if(!prec)prec=17;
          push(pgs,T014,t(1,(u32)prec));
          *p=c;
        }
      }
      /* no argument -> query.  A non-numeric one is malformed: without this it
         would be left on the line and reduce against the nul pushed here, so
         `\p "x"` used to evaluate as `nul "x"` and echo its own argument. */
      else if(!*p||*p=='\n') push(pgs,T014,null);
      else return -1;
    }
  }
  else if(S3(p)&&p[1]=='v'&&p[2]=='\n') {
    p+=2;
    push(pgs,T015,250);
    push(pgs,T014,t(1,1));
    push(pgs,T012,0);
  }
  else if(S3(p)&&p[1]=='V'&&p[2]=='\n') {
    p+=2;
    push(pgs,T015,249);
    push(pgs,T014,t(1,1));
    push(pgs,T012,0);
  }
  else if(S4(p)&&p[1]=='z'&&p[2]=='c'&&p[3]&&strchr(" \n\t",p[3])) {
    push(pgs,T015,248);
    p+=3;
    if(*p) {
      while(*p&&isblank((unsigned char)*p))++p;
      q=p;
      if(*p&&isdigit((unsigned char)*p)) {
        while(*p&&isdigit((unsigned char)*p))++p;
        if(*p&&!strchr(" \n\t/",*p)) return -1;   /* junk after the digits */
        if(*p) {
          c=*p; *p=0;
          int zc=xatoi(q);
          push(pgs,T014,t(1,(u32)zc));
          *p=c;
        }
      }
      else if(!*p||*p=='\n') push(pgs,T014,null);  /* no argument -> query */
      else return -1;                              /* malformed (cf. \p) */
    }
  }
  else if(S3(p)&&p[1]=='j'&&p[2]&&strchr(" \n\t",p[2])) {   /* \j [n]: json indent */
    push(pgs,T015,242);
    p+=2;
    if(*p) {
      while(*p&&isblank((unsigned char)*p))++p;
      q=p;
      if(*p&&isdigit((unsigned char)*p)) {
        while(*p&&isdigit((unsigned char)*p))++p;
        if(*p&&!strchr(" \n\t/",*p)) return -1;   /* junk after the digits */
        if(*p) {
          c=*p; *p=0;
          push(pgs,T014,t(1,(u32)xatoi(q)));
          *p=c;
        }
      }
      else if(!*p||*p=='\n') push(pgs,T014,null);  /* no argument -> query */
      else return -1;                              /* malformed (cf. \p) */
    }
  }
  else if(S3(p)&&p[1]=='e'&&p[2]&&strchr(" \n\t",p[2])) {
    push(pgs,T015,247);
    p+=2;
    if(*p) {
      while(*p&&isblank((unsigned char)*p))++p;
      q=p;
      if(*p&&isdigit((unsigned char)*p)) {
        while(*p&&isdigit((unsigned char)*p))++p;
        if(*p&&!strchr(" \n\t/",*p)) return -1;   /* junk after the digits */
        if(*p) {
          c=*p; *p=0;
          int e=xatoi(q);
          if(e) e=1;
          push(pgs,T014,t(1,(u32)e));
          *p=c;
        }
      }
      else if(!*p||*p=='\n') push(pgs,T014,null);  /* no argument -> query */
      else return -1;                              /* malformed (cf. \p) */
    }
  }
  else if(S3(p)&&p[1]=='d'&&p[2]&&strchr(" \n\t",p[2])) {
    push(pgs,T015,246);
    p+=2;
    if(*p) {
      while(*p&&isblank((unsigned char)*p))++p;
      q=p;
      while(*p&&*p!='\n')++p;
      if(*p) {
        c=*p; *p=0;
        if(!scope_vktp(q)&&strcmp(q,"^")) return 0;
        u=strlen(q)?t(4,sp(q)):null;
        push(pgs,T014,u);
        *p=c;
      }
    }
  }
  /* \m              report both listen ports (token 243)
   * \m i            report inline listen port      (token 245, null arg)
   * \m f            report forking listen port     (token 244, null arg)
   * \m i PORT       start/stop inline listener     (token 245, int  arg)
   * \m f PORT       start/stop forking listener    (token 244, int  arg)
   *
   * The sub-letter terminator check accepts end-of-input (!p[1]) as well
   * as whitespace, so a bare '\m i' at buffer end is recognized. */
  else if(S3(p)&&p[1]=='m'&&p[2]&&strchr(" \n\t",p[2])) {
    p+=2;
    while(*p&&isblank((unsigned char)*p))++p;
    int sub=0;                                    /* 'i' or 'f', 0 if none */
    if((*p=='i'||*p=='f') && (!p[1] || strchr(" \n\t",p[1]))) {
      sub=*p;
      ++p;    /* consume sub letter only; leave '\n' for outer loop */
      while(*p&&isblank((unsigned char)*p))++p;
    }
    /* the optional arg must be a literal port: \m i 5555. An expression
       (\m i CP) is a parse error rather than silently degrading to a
       query plus a stray expression. '/' starts a comment. */
    if(sub && *p && !strchr("\n/",*p) && !isdigit((unsigned char)*p)) return -1;
    push(pgs,T015, sub=='f' ? 244 : sub=='i' ? 245 : 243);
    if(sub && *p && isdigit((unsigned char)*p)) {
      q=p;
      while(*p&&isdigit((unsigned char)*p))++p;
      if(*p && !strchr(" \n\t/",*p)) return -1;  /* \m i 4+4: junk after digits */
      c=*p; *p=0;                                 /* also fine at end-of-buffer */
      int port=xatoi(q);
      push(pgs,T014,t(1,(u32)port));
      *p=c;
    }
    else push(pgs,T014,null);                     /* no port -> query */
  }
  else return 0;
  return 1;
}

static void getmv(pgs *pgs, int t, K st) {
  K s;
  char *mv,*ps; int i=0; int m=4;
  mv=xmalloc(m);
  while(*p&&!strchr("'/\\",*p)) mv[i++]=*p++;
  while(*p&&strchr("'/\\",*p)) {
    if(i==m-1) { m<<=1; mv=xrealloc(mv,m); }
    mv[i++]=*p++;
  }
  mv[i]=0;
  s=tn(3,strlen(mv));
  ps=px(s);
  i(n(s),ps[i]=mv[i]);
  if(t==-3) push(pgs,T015,t(t,st(st,s)));
  else if(t==4) { push(pgs,T015,t(t,st(st,sp(ps)))); _k(s); }
  xfree(mv);
}

K lex(pgs *pgs, int load) {
  int f=1,b,s=0,first=1;
  int pcount=0,scount=0,ccount=0,qcount=0;
  char *q=pgs->p;
  char *q0=q;
  char *q1=q;
  char *tmp;
  line=0;
  while(*q) {
    switch(s) {
    case 0:
      /* skip comments */
      if(first && *q=='/') { ++q; while(*q&&*q!='\n') ++q; continue; }
      if(*q== ' ' && q[1] && q[1]=='/') { q+=2; while(*q&&*q!='\n') ++q; continue; }
      /* `/` right after an opener ( [ { is prefix-position -> comment */
      if(q>pgs->p && (q[-1]=='('||q[-1]=='['||q[-1]=='{') && *q=='/') { ++q; while(*q&&*q!='\n') ++q; continue; }
      first=0;
      if(*q=='\n') {
        first=1;
        if(q[1]) { ++line; q1=q; }
        if(q[1]=='\\' && q[2]=='\n') q[1]=0; /* fold, ignore after \ */
        if(!pcount&&!scount&&!ccount&&!qcount) { q0=q+1; line=0; }
      }
      switch(*q) {
      case '(': ++pcount; break;
      case ')': --pcount; break;
      case '[': ++scount; break;
      case ']': --scount; break;
      case '{': ++ccount; break;
      case '}': --ccount; break;
      case '"': qcount=s=1; break;
      } break;
    case 1:
      switch(*q) {
      case '\\': s=2; break;
      case '"': qcount=s=0; break;
      } break;
    case 2: s=1; break;
    }
    if(pcount<0||scount<0||ccount<0) {
      gline=fileline;
      gline0=line;
      glinei=q-q0; if(glinei<0) glinei=0;
      gline0i=q-q1;
      if(*q1=='\n'||*q1=='\r') gline0i--;
      if(gline0i<0) gline0i=0;
      if(glinep) xfree(glinep);
      glinep=strtok_r(q1,"\n",&tmp); if(glinep) glinep=xstrdup(glinep);
      if(gline0p) xfree(gline0p);  /* free old before reassign, like glinep: a non-repl caller (watch_run) that errors but never reaches the repl's display+free leaks it every fire otherwise */
      gline0p=strtok_r(q0,"\n",&tmp); if(gline0p) gline0p=xstrdup(gline0p);
      return kerror("unmatched error");
    }
    ++q;
  }
  if(pcount||scount||ccount||qcount) {
    gline=fileline;
    gline0=line;
    glinei=q-q0; if(glinei<0) glinei=0;
    gline0i=q-q1-2; if(gline0i<0) gline0i=0;
    if(glinep) xfree(glinep);
    glinep=strtok_r(q1,"\n",&tmp); if(glinep) glinep=xstrdup(glinep);
    if(gline0p) xfree(gline0p);  /* free old before reassign, like glinep (see unmatched-error case) */
    gline0p=strtok_r(q0,"\n",&tmp); if(gline0p) gline0p=xstrdup(gline0p);
    return kerror("open error");
  }

  line=0;
  p0=p1=p=pgs->p;
  while(1) {
    if(!*p) { push(pgs,T020,0); break; }
    b=isblank((unsigned char)*p);
    while(*p&&isblank((unsigned char)*p)) ++p;
    p1=p;
    if(*p=='\r') ++p;
    else if(*p=='\n') { ++p; if(f) push(pgs,T014,null); push(pgs,T013,0); f=1; ++line; p0=p1+1; continue; }
    else if(*p==';') { ++p; if(f) push(pgs,T014,0); push(pgs,T012,0); f=1; continue; }
    else if((b||f||(p>pgs->p&&(p[-1]=='('||p[-1]=='['||p[-1]=='{')))&&*p=='/') { ++p; while(*p&&*p!='\n')++p; continue; }
    else if(S2(p)&&isdigit((unsigned char)*p)&&p[1]==':') {
      /* file verbs de-glued: emit bare 0xcc; a following adverb tokenizes as
         a standalone 0x85 and folds through pgreduce_ cases 0xcc/0xcd. */
      char s[3]={*p,':',0}; p+=2; push(pgs,T015,t(4,st(0xcc,sp(s))));
    }
    else if(S2(p)&&!strncmp("::",p,2)) { p+=2; push(pgs,T015,t(4,st(0x82,sp("::")))); }
    else if(*p=='-') {
      if(S2(p)&&strchr("'/\\",p[1])) getmv(pgs,-3,0xc1);
      else if(S2(p)&&p[1]==':') { push(pgs,T015,t(1,st(0xce,*p))); p+=2; }
      else if(!(b|f)&&(pgs->lt==T014||pgs->lt==T017||pgs->lt==T019)&&!pgs->ll) { ++p; push(pgs,T015,'-'); }
      else if((S2(p)&&isdigit((unsigned char)p[1])) || (S3(p)&&p[1]=='.'&&isdigit((unsigned char)p[2]))) { if(!gn(pgs)) goto parseerror; }
      else { ++p; push(pgs,T015,'-'); }
    }
    else if(f&&*p=='\\') {
      int gb=gback(pgs,load);
      if(gb<0) goto parseerror;                   /* recognized but malformed (\m i EXPR) */
      if(!gb) {
        if(opencode) {
#ifdef FUZZING
          if(system("echo fuzz_sandbox_stubbed")){} /* rc ignored: shell errors do not break lex */
#else
          if(system(p+1)){} /* rc ignored: shell errors do not break lex */
#endif
        }
        else { /* trace in lambda */
          if(p[1]&&strchr("'/\\",p[1])) goto parseerror;
          push(pgs,T015,t(4,st(0xd8,sp("\\"))));
          ++p;
          continue;
        }
        while(*p&&*p!='\n')++p;
      }
    }
    else if(b&&*p=='\\') { /* trace in opencode 1 + \2 3 */
      if(p[1]&&strchr("'/\\",p[1])) goto parseerror;
      push(pgs,T015,t(4,st(0xd8,sp("\\"))));
      ++p;
      continue;
    }
    else if((*p&&isdigit((unsigned char)*p))||(S2(p)&&*p=='.'&&isdigit((unsigned char)p[1]))) { if(!gn(pgs)) goto parseerror; }
    else if(*p&&strchr("'/\\",*p)) getmv(pgs,-3,0x85); /* ??? */
    else if(*p&&strchr(P,*p)) {
      if(S2(p)&&strchr("'/\\",p[1])) getmv(pgs,-3,0xc1);
      else if(S2(p)&&p[1]==':') { push(pgs,T015,t(1,st(0xce,*p))); p+=2; }
      else if(S2(p)&&*p=='.'&&isalpha((unsigned char)p[1])) gname(pgs);
      else { push(pgs,T015,*p); ++p; } }
    else if(*p=='(') { ++p; push(pgs,T016,0); }
    else if(*p==')') { ++p; push(pgs,T017,0); }
    else if(*p=='[') { ++p; push(pgs,T018,0); }
    else if(*p==']') { ++p; push(pgs,T019,0); if(*p&&strchr("'/\\",*p)) getmv(pgs,-3,0x85); }
    else if(*p=='{') { if(!gf(pgs)) goto parseerror; }
    else if(*p=='`') { if(!gsym(pgs)) goto parseerror; }
    else if(*p=='"') gc(pgs);
    else if(isalpha((unsigned char)*p)) gname(pgs);
    else goto parseerror;
    f=0;
  }
  return 0;
parseerror:
  glinei=p-p0; if(glinei<0) glinei=0;
  if(glinep) xfree(glinep);
  glinep=strtok_r(p1,"\n",&tmp); if(glinep) glinep=xstrdup(glinep);
  return kerror("parse");
}
