#include "io.h"
#include "endian.h"
#ifdef _WIN32
#undef rc
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#define strtok_r strtok_s
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <signal.h>
#include <poll.h>
#include <dlfcn.h>
#endif
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <ctype.h>
#include "b.h"
#include "ms.h"
#include "ipc.h"
#include "dict.h"

static K ferr(char *f, i32 e) {
  K r;
  char *s,*b;
#ifdef _WIN32
  char buf[256];
  strerror_s(buf,sizeof(buf),e);
  s=buf;
#else
  s=strerror(e);
#endif
  b=xmalloc(strlen(f)+strlen(s)+3);
  sprintf(b,"%s: %s",f,s);
  r=kerror(b);
  xfree(b);
  return r;
}

#ifdef _WIN32
/* Like ferr, but for the Win32 API (GetLastError + FormatMessage) rather than
   errno.  Used by the native onecolon1 file-mapping path. */
static K wferr(char *f) {
  K r;
  char *b,buf[256];
  DWORD e=GetLastError(),k;
  k=FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
                   0,e,0,buf,sizeof(buf),0);
  while(k && (buf[k-1]=='\n'||buf[k-1]=='\r'||buf[k-1]==' ')) buf[--k]=0;
  if(!k) snprintf(buf,sizeof(buf),"win32 error %lu",(unsigned long)e);
  b=xmalloc(strlen(f)+strlen(buf)+3);
  sprintf(b,"%s: %s",f,buf);
  r=kerror(b);
  xfree(b);
  return r;
}
#endif

static FILE* fopen__(FILE **fp, const char *p, const char *m) {
#ifdef _WIN32
  if(fopen_s(fp, p, m)) *fp = 0;
#else
  *fp = fopen(p, m);
#endif
  return *fp;
}

/* Write the whole buffer, then flush+close, surfacing a short write or a
   deferred flush failure (typically ENOSPC -- disk full) as an io error
   instead of silently truncating the file. A single fwrite of a >2GB buffer
   is fine (glibc loops internally), so a short return is a real device
   error; with buffered stdio the error often only shows up at fclose, so
   close here and check it. *fp is always consumed (closed). Returns null on
   success, an error K otherwise. */
static K fwclose_(const void *p, size_t n, FILE *fp) {
  int err = (n && fwrite(p,1,n,fp)!=n) || ferror(fp);
  int eno = err ? errno : 0;
  if(fclose(fp) && !err) { err=1; eno=errno; }
  return err ? ferr("write",eno) : null;
}

#ifdef FUZZING
/* Under FUZZING, all filesystem-touching verbs are stubbed. Rationale: we're
 * not trying to fuzz libc fopen/fread/stat; we want to fuzz the interpreter.
 * Sandboxing real FS calls caused sporadic SEGVs across parallel afl-fuzz
 * workers racing on shared state (unlink/rename/stat interleaving), and those
 * crashes never reproduced in single-process replay. Stubbing eliminates the
 * whole race surface with negligible coverage loss. */
static K fopen_(K x, const char *m, FILE **fp) {
  (void)m;
  if(s(x) || (tx!=3 && tx!=-3 && tx!=4)) return KERR_TYPE;
  *fp = 0;
  return KERR_DOMAIN;
}
static K fsize_(K x, size_t *bs) {
  (void)bs;
  if(s(x) || (tx!=3 && tx!=-3 && tx!=4)) return KERR_TYPE;
  return KERR_DOMAIN;
}
#else
static K fopen_(K x, char *m, FILE **fp) {
  char b[2]={0},*s=b;
  if(s(x)) return KERR_TYPE;
  if(tx==4) s = sk(x);
  else if(tx==3) b[0] = ck(x);
  else if(tx==-3) s = px(x);
  else return KERR_TYPE;
  *fp = fopen__(fp,s,m);
  if(!*fp) {
    K err=ferr(s,errno);
    return err;
  }
  return null;
}

#ifdef _WIN32
static K fsize_(K x, size_t *bs) {
  K r=null;
  char b[2]={0},*s=b;
  struct _stat64 t;
  if(s(x)) return KERR_TYPE;
  if(tx==4) s=sk(x);
  else if (tx==3) s[0]=ck(x);
  else if (tx==-3) s=px(x);
  else return KERR_TYPE;
  if(_stat64(s,&t) == -1) r=ferr(s,errno);
  else *bs=t.st_size;
  return r;
}
#else
static K fsize_(K x, size_t *bs) {
  K r=null;
  char b[2]={0},*s=b;
  struct stat t;
  if(s(x)) return KERR_TYPE;
  if(tx==4) s=sk(x);
  else if(tx==3) s[0]=ck(x);
  else if(tx==-3) s=px(x);
  else return KERR_TYPE;
  if(stat(s,&t) == -1) r=ferr(s,errno);
  else *bs=t.st_size;
  return r;
}
#endif
#endif

/* VSIZE returns on failure, so it can't run where a live buffer would leak;
   wrap it so readall_ can check a prospective size and free first. */
static K vchk_(size_t n) { VLEN((i64)n); return null; }

/* Validate a file-slice offset/count before converting it to size_t. Integer
   null/infinity values are controls, not the finite i32 bit patterns; floats
   follow the same finite, non-negative rule. */
static K slice_size_(K x, size_t *z) {
  if(s(x)) return KERR_TYPE;
  if(T(x)==1) {
    i32 v=ik(x);
    if(v<0 || v==INT32_MAX) return KERR_DOMAIN;
    *z=(size_t)v;
    return null;
  }
  if(T(x)==8) {
    i64 v=jk(x);
    if(v<0 || v==J_INF || (u64)v>(u64)SIZE_MAX) return KERR_DOMAIN;
    *z=(size_t)v;
    return null;
  }
  if(T(x)==2 || T(x)==9) {
    double v=T(x)==2 ? fk(x) : (double)ek(x);
    if(!isfinite(v) || v<0 || v>=(double)SIZE_MAX) return KERR_DOMAIN;
    *z=(size_t)v;
    return null;
  }
  return KERR_TYPE;
}

/* Seek to a validated byte offset without narrowing it through long on
   Windows, where fseek remains 32-bit even though _stat64 reports larger
   files. The round-trip check also keeps narrow-off_t POSIX builds safe. */
static int fseek_size_(FILE *fp, size_t z) {
#ifdef _WIN32
  if((u64)z>(u64)INT64_MAX) return -1;
  return _fseeki64(fp,(i64)z,SEEK_SET);
#else
  off_t o=(off_t)z;
  if(o<0 || (size_t)o!=z) return -1;
  return fseeko(fp,o,SEEK_SET);
#endif
}

/* Read stream fp to EOF into an xmalloc'd buffer (*pb, length *pn). bs (from
   fsize_) is only a capacity hint: procfs/sysfs files stat as 0 bytes, and a
   file can grow between the stat and the read, so trusting st_size drops
   data. When the hint is exact this costs one extra fgetc over the old
   single fread. Consumes nothing; on error the buffer is freed and the
   error K returned. Returns null on success (*pb valid even when *pn==0). */
static K readall_(FILE *fp, size_t bs, char **pb, size_t *pn) {
  size_t cap = bs ? bs : 4096, n = 0, g;
  char *b = xmalloc(cap);
  *pb = 0;                        /* outputs defined on every path (analyzer) */
  *pn = 0;
  for(;;) {
    if(n == cap) {                  /* buffer full: probe EOF before growing */
      int c = fgetc(fp);
      if(c == EOF) break;
      K e = vchk_(cap << 1);
      if(E(e)) { xfree(b); return e; }
      cap <<= 1;
      b = xrealloc(b, cap);
      b[n++] = (char)c;
    }
    size_t want = cap - n;
    g = fread(b + n, 1, want, fp);
    n += g;
    if(g < want) break;             /* a short count is EOF or an error: reading
                                       on would be a read at EOF, or one from a
                                       position the error left undefined */
  }
  if(ferror(fp)) { xfree(b); return kerror("io"); }
  if(n == cap) b = xrealloc(b, cap + 1);
  b[n] = 0;
  *pb = b;
  *pn = n;
  return null;
}

/* ---- delimited text (csv), RFC 4180 ----
   (s;d)0:f   d a char: the field delimiter; no header -> list of columns
   (s;,d)0:f  d enlisted: the first record names the columns -> dict
   s is the fixed-width letter string (I J E F C S; blank skips a field).
   A field that starts with a quote runs to the next lone quote; a doubled
   quote inside it is a literal quote; delimiters and line breaks inside
   quotes are data.  Outside quotes LF or CRLF ends a record, empty lines are
   skipped, and a record with the wrong field count is a length error.
   The tokenizer works over a byte range from an explicit position, so a
   chunked reader could drive it; this one runs it once over the file. */
typedef struct { char *s; u64 n; } csvf;

/* One field at *pp.  A quoted field is unescaped in place (the write cursor
   never passes the read cursor, so bytes past the field's original end are
   untouched).  *last is set when the field ended its record (line break or
   end of buffer).  parse error for a quote that never closes, or a closing
   quote followed by anything but a delimiter or line break. */
static K csvfld_(char **pp, char *end, char d, csvf *f, int *last) {
  char *p=*pp,*w;
  *last=0;
  if(p<end && *p=='"') {
    f->s=w=++p;
    for(;;) {
      if(p>=end) return KERR_PARSE;
      if(*p=='"') {
        if(p+1<end && p[1]=='"') { *w++='"'; p+=2; continue; }
        ++p; break;
      }
      *w++=*p++;
    }
    f->n=(u64)(w-f->s);
    if(p>=end) { *last=1; *pp=end; return null; }
    if(*p==d) { *pp=p+1; return null; }
    if(*p=='\n') { *last=1; *pp=p+1; return null; }
    if(*p=='\r' && (p+1==end || p[1]=='\n')) { *last=1; *pp=(p+1==end)?end:p+2; return null; }
    return KERR_PARSE;
  }
  f->s=p;
  while(p<end && *p!=d && *p!='\n') ++p;
  f->n=(u64)(p-f->s);
  if(p<end && *p==d) { *pp=p+1; return null; }
  if(f->n && f->s[f->n-1]=='\r') f->n--;   /* CRLF */
  *last=1;
  *pp=(p<end)?p+1:end;
  return null;
}

/* One record into f[0..*nf): more than nmax fields is a length error (the
   caller checks for fewer). */
static K csvrow_(char **pp, char *end, char d, csvf *f, u64 nmax, u64 *nf) {
  u64 k=0; int last=0; K e;
  do {
    if(k>=nmax) return KERR_LENGTH;
    e=csvfld_(pp,end,d,&f[k],&last); if(E(e)) return e;
    ++k;
  } while(!last);
  *nf=k;
  return null;
}

static char* csvskip_(char *p, char *end) {   /* skip empty lines */
  for(;;) {
    if(p<end && *p=='\n') { ++p; continue; }
    if(p+1<end && *p=='\r' && p[1]=='\n') { p+=2; continue; }
    if(p+1==end && *p=='\r') return end;
    return p;
  }
}

/* NUL-terminate a field in place, trimmed of blanks (the byte after a field
   is always a consumed delimiter, line break, quote or the buffer's own
   terminator, so the write is in bounds and clobbers nothing unread) */
static char* csvtrim_(csvf *f) {
  char *s=f->s,*e=s+f->n;
  while(s<e && isspace((unsigned char)*s)) ++s;
  while(e>s && isspace((unsigned char)e[-1])) --e;
  *e=0;
  return s;
}

/* p: the letter string; n: its non-blank count; z0[0..N): the file bytes
   (writable scratch, N+1 allocated).  Columns grow by doubling; each column's
   count is set on every exit so a partial result frees cleanly. */
static K csvread_(K p, u32 n, char d, int hdr, char *z0, size_t N) {
  K r=0,e=0,*prk=0;
  char *ppc=px(p),*z=z0,*end=z0+N,*s;
  char **hk=0;              /* header names, interned, one per kept column */
  u64 nl=n(p),m=256,k=0,nf,i,j;
  csvf *f=xmalloc((nl+1)*sizeof(csvf));
  if(hdr) {
    z=csvskip_(z,end);
    if(z>=end) { e=KERR_LENGTH; goto cleanup; }   /* no header record */
    e=csvrow_(&z,end,d,f,nl,&nf); if(E(e)) goto cleanup;
    if(nf!=nl) { e=KERR_LENGTH; goto cleanup; }
    hk=xmalloc((n+1)*sizeof(char*));
    for(i=0,j=0;i<nl;i++) {
      if(ppc[i]==' ') continue;
      s=csvtrim_(&f[i]);
      if(!dkeyok(s)) { e=KERR_DOMAIN; goto cleanup; }  /* a column name must be a name (dict.c) */
      hk[j++]=sp(s);
    }
  }
  r=tn(0,n); prk=px(r);
  for(i=0,j=0;i<nl;i++) {
    switch(ppc[i]) {
    case 'I': prk[j++]=tn(1,m); break;
    case 'J': prk[j++]=tn(8,m); break;
    case 'E': prk[j++]=tn(9,m); break;
    case 'F': prk[j++]=tn(2,m); break;
    case 'C': prk[j++]=tn(0,m); break;
    case 'S': prk[j++]=tn(4,m); break;
    }
  }
  for(;;) {
    z=csvskip_(z,end);
    if(z>=end) break;
    e=csvrow_(&z,end,d,f,nl,&nf); if(E(e)) goto cleanup;
    if(nf!=nl) { e=KERR_LENGTH; goto cleanup; }
    if(k==m) {
      if(m>=(u64)VMAX/2) { e=KERR_WSFULL; goto cleanup; }
      m<<=1;
      for(j=0;j<n;j++) prk[j]=kresize(prk[j],m);
    }
    for(i=0,j=0;i<nl;i++) {
      switch(ppc[i]) {
      case 'I': ((i32*)px(prk[j]))[k]=xatoi(csvtrim_(&f[i])); j++; break;
      case 'J': ((i64*)px(prk[j]))[k]=xatol(csvtrim_(&f[i])); j++; break;
      case 'E': ((float*)px(prk[j]))[k]=xstrtoe(csvtrim_(&f[i])); j++; break;
      case 'F': ((double*)px(prk[j]))[k]=xstrtod(csvtrim_(&f[i])); j++; break;
      case 'C': ((K*)px(prk[j]))[k]=tnv(3,(i64)f[i].n,xmemdup0(f[i].s,f[i].n)); j++; break;
      case 'S': ((char**)px(prk[j]))[k]=sp(csvtrim_(&f[i])); j++; break;
      }
    }
    ++k;
  }
  for(j=0;j<n;j++) n(prk[j])=k;
  if(hdr) {      /* the columns move into a dict keyed by the header */
    K dd=dnew();
    for(j=0;j<n;j++) {
      e=dset(dd,hk[j],prk[j]);
      if(E(e)) { for(i=j;i<n;i++) _k(prk[i]); n(r)=0; _k(r); _k(dd); r=0; goto cleanup; }
      _k(prk[j]);   /* the dict's reference is the only one now */
    }
    n(r)=0; _k(r); r=dd;
  }
  xfree(f); if(hk) xfree(hk);
  return r;
cleanup:
  if(r) { for(j=0;j<n;j++) n(prk[j])=k; _k(r); }
  xfree(f); if(hk) xfree(hk);
  return e;
}

/* ---- csv writer: f 0: d ----
   A dict of equal-length columns: a header of the keys, then one record per
   row.  Numbers print as 5: does at \p (no j/e suffix); nulls are empty
   fields; float infinities are inf/-inf (what 0: reads back, and what other
   tools read); a string or symbol is quoted when it holds the delimiter, a
   quote, CR or LF, with inner quotes doubled. */
typedef struct { char *b; size_t n,c; } csvb;
static void cput_(csvb *o, const char *s, size_t n) {
  if(o->n+n+1>o->c) { while(o->n+n+1>o->c) o->c<<=1; o->b=xrealloc(o->b,o->c); }
  memcpy(o->b+o->n,s,n); o->n+=n;
}
static void cputc_(csvb *o, char c) { cput_(o,&c,1); }
static void cputq_(csvb *o, const char *s, size_t n, char d) {
  size_t i; int q=0;
  for(i=0;i<n;i++) if(s[i]==d||s[i]=='"'||s[i]=='\n'||s[i]=='\r') { q=1; break; }
  if(!q) { cput_(o,s,n); return; }
  cputc_(o,'"');
  for(i=0;i<n;i++) { if(s[i]=='"') cputc_(o,'"'); cputc_(o,s[i]); }
  cputc_(o,'"');
}
static void cputf_(csvb *o, double f, int e32) {
  char ds[256];
  if(isnan(f)) return;
  if(isinf(f)) { if(f>0) cput_(o,"inf",3); else cput_(o,"-inf",4); return; }
  if(e32) kfmte(ds,(float)f); else kfmtf(ds,f);
  cput_(o,ds,strlen(ds));
}
static K cputa_(csvb *o, K x, char d) {   /* an atom (or string) in a list column */
  char ds[32];
  if(s(x)) return KERR_TYPE;
  switch(T(x)) {
  case 1: if(ik(x)!=INT32_MIN) { sprintf(ds,"%d",ik(x)); cput_(o,ds,strlen(ds)); } break;
  case 8: if(jk(x)!=J_NULL) { sprintf(ds,"%lld",(long long)jk(x)); cput_(o,ds,strlen(ds)); } break;
  case 2: cputf_(o,fk(x),0); break;
  case 9: cputf_(o,(double)ek(x),1); break;
  case 3: { char c=(char)ck(x); cputq_(o,&c,1,d); break; }
  case 4: cputq_(o,sk(x),strlen(sk(x)),d); break;
  case 6: break;
  case -3: cputq_(o,px(x),(size_t)n(x),d); break;
  default: return KERR_TYPE;
  }
  return null;
}
static K cputcell_(csvb *o, K c, u64 i, char d) {   /* row i of column c */
  char ds[32];
  switch(T(c)) {
  case -1: { i32 v=((i32*)px(c))[i]; if(v!=INT32_MIN) { sprintf(ds,"%d",v); cput_(o,ds,strlen(ds)); } break; }
  case -8: { i64 v=((i64*)px(c))[i]; if(v!=J_NULL) { sprintf(ds,"%lld",(long long)v); cput_(o,ds,strlen(ds)); } break; }
  case -2: cputf_(o,((double*)px(c))[i],0); break;
  case -9: cputf_(o,(double)((float*)px(c))[i],1); break;
  case -3: cputq_(o,(char*)px(c)+i,1,d); break;
  case -4: { char *s=((char**)px(c))[i]; cputq_(o,s,strlen(s),d); break; }
  case  0: return cputa_(o,((K*)px(c))[i],d);
  default: return KERR_TYPE;
  }
  return null;
}
/* the whole text into a fresh buffer (*pb, *pn bytes, NUL-terminated) */
static K csvtext_(K x, char d, char **pb, size_t *pn) {
  K *pd=px(x),*pv,e; char **pk; u64 ncol,nrow=0,i,j; csvb o;
  pk=px(pd[0]); pv=px(pd[1]); ncol=n(pd[0]);
  for(i=0;i<ncol;i++) {
    K c=pv[i];
    if(s(c)||T(c)>0) return KERR_TYPE;      /* a column is a vector or a list */
    if(i==0) nrow=n(c); else if(n(c)!=nrow) return KERR_LENGTH;
  }
  o.c=4096; o.n=0; o.b=xmalloc(o.c);
  if(ncol) {
    for(i=0;i<ncol;i++) { if(i) cputc_(&o,d); cputq_(&o,pk[i],strlen(pk[i]),d); }
    cputc_(&o,'\n');
  }
  for(j=0;j<nrow;j++) {
    for(i=0;i<ncol;i++) {
      if(i) cputc_(&o,d);
      e=cputcell_(&o,pv[i],j,d);
      if(E(e)) { xfree(o.b); return e; }
    }
    cputc_(&o,'\n');
  }
  o.b[o.n]=0;
  *pb=o.b; *pn=o.n;
  return null;
}
static K csvwrite_(K a, K x) {
  K e; char *b; size_t n; FILE *fp=0;
  e=csvtext_(x,',',&b,&n); if(E(e)) return e;
  e=fopen_(a,"wb",&fp); if(E(e)) { xfree(b); return e; }
  e=fwclose_(b,n,fp);      /* consumes fp; catches disk full */
  xfree(b);
  return e;
}

static K b0colon(K x) {
  K *pxk,r=null;
  if(x && 0x80==s(x)) {    /* ` 0: dict -- csv to the console */
    char *b; size_t n;
    K e=csvtext_(x,',',&b,&n); if(E(e)) return e;
    fwrite(b,1,n,stdout); xfree(b);
    return null;
  }
  if(!x || s(x)) return KERR_TYPE;
  switch(tx) {
  case  3: printf("%c",ck(x)); break;
  /* whole strings per fwrite, not putchar per byte: stdout is _IONBF (main.c),
     so each putchar was a write syscall -- a 400KB `0:jk x through a pty
     and rlwrap looked hung */
  case -3: fwrite(px(x),1,nx,stdout); break;
  case  0:
    PXK;
    i(nx,if(s(pxk[i])||-3!=T(pxk[i])) return KERR_TYPE)
    i(nx,fwrite(px(pxk[i]),1,n(pxk[i]),stdout); putchar('\n'))
    break;
  default: r=KERR_TYPE;
  }
  return r;
}

static char* readstdin(u64 *n) {
  u64 max = 1024, m = 0;
  char *b = xmalloc(max);
  char c;
  /* Raw 1-byte reads, matching the repl's poll_getc: stdio buffering on stdin
     must stay empty (see repl.c) */
  for(;;) {
#ifdef _WIN32
    int r = _read(0, &c, 1);
#else
    ssize_t r = read(STDIN_FILENO, &c, 1);
#endif
    if(r <= 0 || c == '\n') break;
    if(m + 1 >= max) {
      max<<=1; b = xrealloc(b, max);
    }
    b[m++] = c;
  }
  b[m] = '\0';
  if (n) *n = m;
  return b;
}
static K zerocolon1(K x) {
  K r=0,e,*prk;
  FILE *fp;
  size_t bs=0, n=0;
  char *b=0, *line, *end;
  i64 i=0, m=2;

  if(s(x) || (tx!=3 && tx!=-3 && tx!=4)) return KERR_TYPE;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) {
    u64 n;
    char *s=readstdin(&n);
    r=tnv(3,n,s);
    return r;
  }
  EC(fsize_(x,&bs));
  VLEN((i64)bs);
  EC(fopen_(x,"rb",&fp));
  e=readall_(fp,bs,&b,&n);
  fclose(fp);
  if(E(e)) return e;

  PRK(m);
  line=b;
  end=b+n;
  while(line<end) {
    char *nl=memchr(line,'\n',end-line);
    size_t len=nl?(size_t)(nl-line):(size_t)(end-line);
    /* normalize DOS endings: strip trailing '\r' before '\n' */
    if(len>0 && line[len-1]=='\r') len--;
    if(i==m) {
      if(m>=VMAX/2) { n(r)=i; _k(r); xfree(b); return KERR_WSFULL; }
      m<<=1; r=kresize(r,m); prk=px(r);
    }
    prk[i++]=tnv(3,len,xmemdup0(line,len));
    line=nl?nl+1:end;
  }
  xfree(b);
  n(r)=i;
  return r;
cleanup:
  return e;
}

static K zerocolon2(K a, K x) {
  K r=null,e=0,p=0,q=0,ff=0,*prk,*pak,*pxk;
  FILE *fp=0;
  size_t B=0,N=0,NN=0;
  u32 i,j,n,u;       /* field-level: i,j field index, n field count */
  u64 L=0;           /* row width = SUM of the field widths -- must be 64-bit:
                        each width is range-checked individually below, but in
                        a u32 the SUM wrapped mod 2^32, so widths of e.g.
                        1431655770 1431655768 1431655768 (total 2^32+10) gave
                        L==10, passed the `rowlen != L` gate on a 10-byte row,
                        and then `u=pqi[i]; g=z[u]; z[u]=0;` read AND wrote
                        ~1.4GB past the row buffer -- a SIGSEGV from an 11-byte
                        file, and in the 'C' arm an out-of-bounds read copied
                        straight into a gk value (heap disclosure).  With L in
                        64 bits the gate rejects it, and since the widths are
                        non-negative and sum to L==rowlen, every field offset
                        is then in bounds by construction. */
  u64 k,m;           /* row index / row count -- must be 64-bit (>2^32 rows) */
  char *ppc,*z,*pz,*z0=0,g;
  i32 *pqi=0;
  char dl=0; int hdr=0,csv=0;   /* the delimited-text (csv) form of the schema */

  if(s(a) || (s(x) && 0x80!=s(x))) return KERR_TYPE;
  if((ta==4&&!strlen(sk(a))) || (ta==-3&&!na)) return b0colon(x);

  switch(ta) {
  case -3: case 3: case 4:  /* file write */
    if(0x80==s(x)) { e=csvwrite_(a,x); if(E(e)) return e; break; }  /* a dict of columns -> csv */
    switch(tx) {
    case 0:  /* mixed list of lines */
      EC(fopen_(a,"wb",&fp));
      pxk=px(x);
      /* fwrite the whole string + \n in one or two calls instead of
       * fputc per byte. Cuts the syscall count dramatically when stdout
       * is _IONBF (interactive case), which in turn reduces interleaving
       * between forked-server children sharing the same tty. */
      for(i=0;i<nx;i++) {
        if(s(pxk[i])||T(pxk[i])!=-3) { fclose(fp); return KERR_TYPE; }
        fwrite(px(pxk[i]),1,n(pxk[i]),fp);
        fputc('\n',fp);
      }
      e=fwclose_(0,0,fp); fp=0;  /* flush+close; catch disk full */
      if(E(e)) return e;
      break;
    case -3:  /* single string */
      EC(fopen_(a,"wb",&fp));
      fwrite(px(x),1,nx,fp);
      fputc('\n',fp);
      e=fwclose_(0,0,fp); fp=0;  /* flush+close; catch disk full */
      if(E(e)) return e;
      break;
    default: return KERR_TYPE;
    } break;
  case 0:  /* file read with schema */
    if(na!=2) return KERR_LENGTH;
    if(s(x)) return KERR_TYPE;
    pak=px(a);
    p=pak[0]; q=pak[1];
    if(s(p)||T(p)!=-3) return KERR_TYPE;
    if(s(q)) return KERR_TYPE;

    ppc=px(p);
    i(n(p),if(!strchr("IJEFCS ",ppc[i])) return KERR_TYPE)
    n=0; i(n(p),if(ppc[i]!=' ') ++n)
    VSIZE((i32)n);

    if(T(q)==3 || (T(q)==-3 && n(q)==1)) {
      /* (s;d) with a char d: delimited text (csv); d enlisted: header record */
      csv=1; hdr=(T(q)==-3);
      dl = T(q)==3 ? (char)ck(q) : *(char*)px(q);
      if(dl=='"'||dl=='\n'||dl=='\r') return KERR_DOMAIN;
    }
    else {
      if(T(q)!=-1) return KERR_TYPE;
      if(n(p)!=n(q)) return KERR_LENGTH;
      pqi=px(q);
      L=0; i(n(q),
        if(pqi[i]<0||pqi[i]==INT32_MAX) return KERR_INT;
        if((u64)pqi[i]>UINT64_MAX-L) return KERR_WSFULL;
        L+=(u64)pqi[i])
    }

    if(tx==0) {
      if(nx!=3) return KERR_TYPE;
      pxk=px(x);
      if(s(pxk[0])||(T(pxk[0])!=-3 && T(pxk[0])!=3 && T(pxk[0])!=4)) return KERR_TYPE;
      /* offset/count types validated by slice_size_ */
      EC(slice_size_(pxk[1],&B));
      EC(slice_size_(pxk[2],&N));
      ff=pxk[0];
    }
    else {
      ff=x;
      EC(fsize_(ff,&NN));
      B=0; N=NN;
    }
    VLEN((i64)N);

    EC(fopen_(ff,"rb",&fp));
    EC(fsize_(ff,&NN));
    //if(B+N>NN) { fclose(fp); return KERR_LENGTH; }
    if(N>NN || B>NN-N) { e = KERR_LENGTH; goto cleanup; }

    z0=z=xmalloc(N+1); z[N]=0;
    if(fseek_size_(fp,B)) { e=kerror("io"); goto cleanup; }
    if(fread(z,1,N,fp)!=N) {
      int ioe=ferror(fp);
      fclose(fp);
      xfree(z0);
      if(ioe) return kerror("io");
      return KERR_LENGTH;
    }

    if(csv) { r=csvread_(p,n,dl,hdr,z0,N); break; }
    if(!L) { fclose(fp); xfree(z0); return KERR_TYPE; }
    m=0;
    for(char *zr=z0; zr<z0+N;) {
      if(*zr=='\n') { ++zr; continue; }
      char *nl=memchr(zr,'\n',(z0+N)-zr);
      if(!nl) nl=z0+N;
      ++m;
      zr=(nl<z0+N)?nl+1:nl;
    }
    if(m>=(u64)VMAX) { e=KERR_WSFULL; goto cleanup; } /* row count -> column length */
    j=0;
    r=tn(0,n); prk=px(r);
    for(i=0;i<n(p);i++) {
      if(ppc[i]=='I') prk[j++] = tn(1,m);
      else if(ppc[i]=='F') prk[j++] = tn(2,m);
      else if(ppc[i]=='J') prk[j++] = tn(8,m);
      else if(ppc[i]=='E') prk[j++] = tn(9,m);
      else if(ppc[i]=='C') prk[j++] = tn(0,m);
      else if(ppc[i]=='S') prk[j++] = tn(4,m);
    }

    k=0;
    while(z<z0+N) {
      if(*z=='\n') { ++z; continue; }

      char *nl = memchr(z, '\n', (z0 + N) - z);  /* find newline */
      if(!nl) nl = z0 + N;
      size_t rowlen = nl - z;
      // normalize DOS endings: trim trailing '\r' before '\n'
      if(rowlen > 0 && z[rowlen-1] == '\r') { rowlen--; nl--; }
      if(rowlen != L) { e=KERR_LENGTH; goto cleanup; }  /* length, row too short */

      z[L]=0;
      for(i=0,j=0;i<n(q);i++) {
        u=pqi[i];
        g=z[u];
        z[u]=0;
        if(ppc[i]=='I') {
          pz=z+pqi[i]-1; while(pz>z && isspace((unsigned char)*pz)) --pz; pz[1]=0;
          pz=z; while(isspace((unsigned char)*pz)) ++pz;
          i32 *pi=px(prk[j]);
          pi[k]=xatoi(pz);
          j++;
        }
        else if(ppc[i]=='F') {
          pz=z+pqi[i]-1; while(pz>z && isspace((unsigned char)*pz)) --pz; pz[1]=0;
          pz=z; while(isspace((unsigned char)*pz)) ++pz;
          double *pd=px(prk[j]);
          pd[k]=xstrtod(pz);
          j++;
        }
        else if(ppc[i]=='J') {
          pz=z+pqi[i]-1; while(pz>z && isspace((unsigned char)*pz)) --pz; pz[1]=0;
          pz=z; while(isspace((unsigned char)*pz)) ++pz;
          i64 *pj=px(prk[j]);
          pj[k]=xatol(pz);
          j++;
        }
        else if(ppc[i]=='E') {
          pz=z+pqi[i]-1; while(pz>z && isspace((unsigned char)*pz)) --pz; pz[1]=0;
          pz=z; while(isspace((unsigned char)*pz)) ++pz;
          float *pe=px(prk[j]);
          pe[k]=xstrtoe(pz);  /* f32-aware: 0ne/0ie/-0ie, dotted/exponent trailing-e */
          j++;
        }
        else if(ppc[i]=='C') {
          K *pcell=px(prk[j]);
          pcell[k]=tnv(3,pqi[i],xmemdup0(z,pqi[i]));
          j++;
        }
        else if(ppc[i]=='S') {
          pz=z+pqi[i]-1; while(pz>z && isspace((unsigned char)*pz)) --pz; pz[1]=0;
          pz=z; while(isspace((unsigned char)*pz)) ++pz;
          char **psym=px(prk[j]);
          psym[k]=sp(pz);
          j++;
        }
        z[u]=g;
        z+=pqi[i];
      }
      ++z;
      ++k;
    }
    j=0;
    i(n(p),if(ppc[i]!=' ') n(prk[j++])=k)
    break;
  default: r=KERR_TYPE;
  }

  if(fp) fclose(fp);
  if(z0) xfree(z0);
  return r;
cleanup:
  if(fp) fclose(fp);
  if(z0) xfree(z0);
  if(r) _k(r);
  return e;
}

K zerocolon(K a, K x) {
  K r;
  if(a) r=zerocolon2(a,x);
  else r=zerocolon1(x);
  return r;
}

static K twocolon1(K x);
#if defined(FUZZING)
/* Deterministic full-read fallback for AFL (no zero-copy maps under fuzzing). */
static K onecolon1(K x) {
  if(s(x)) return KERR_TYPE;
  return twocolon1(x);
}
#elif defined(_WIN32)
/* Native Windows file mapping: PAGE_WRITECOPY/FILE_MAP_COPY is the exact
   equivalent of POSIX MAP_PRIVATE|PROT_READ|PROT_WRITE (copy-on-write), so
   amends hit private pages just like the POSIX path.  The view survives
   closing both the file and mapping handles, so the free path (k.core/k.c)
   only needs UnmapViewOfFile on the base -- no stored handle.  Windows is
   LE-only, so the big-endian swap the POSIX path does is not needed. */
static K onecolon1(K x) {
  K r;
  i32 t;
  u64 c;
  char *s,hdr[24];
  HANDLE fh,mh;
  void *v;
  size_t len;
  DWORD rd;
  if(s(x)) return KERR_TYPE;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) return KERR_LENGTH;
  if(tx==4) s=sk(x);
  else if(tx==-3) s=px(x);
  else return KERR_TYPE;
  fh=CreateFileA(s,GENERIC_READ,FILE_SHARE_READ,0,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,0);
  if(fh==INVALID_HANDLE_VALUE) return wferr(s);
  if(!ReadFile(fh,hdr,24,&rd,0)) { K e=wferr(s); CloseHandle(fh); return e; }
  /* A mappable vector always has a 24-byte header + data, so a file shorter
     than 24 bytes can only be a serialized atom/small object -- hand it to 2:
     (matches the POSIX path, whose short-read-tolerant header parse falls
     through to twocolon1 for any non -1/-2/-3 type). */
  if(rd<24) { CloseHandle(fh); return twocolon1(x); }
  if(hdr[0]!=3 && hdr[0]!=2) { CloseHandle(fh); return kerror("header"); } /* v3 + v1's v2 */
  memcpy(&t,hdr+4,sizeof(i32));
  memcpy(&c,hdr+16,sizeof(u64));
  gk_ld_arr(&t,&t,1,sizeof(i32)); /* header is little-endian on disk */
  gk_ld_arr(&c,&c,1,sizeof(u64));
  if(t!=-1&&t!=-2&&t!=-3) { CloseHandle(fh); return twocolon1(x); }
  /* Validate c against the real file size before computing len -- see the
     POSIX path. CreateFileMapping's maxsize-0 sizes the mapping OBJECT to the
     file, but MapViewOfFile's length arg (24+len) is what's actually mapped,
     and a huge c overflows c*elemsize to a small len: a tiny view with
     n(r)=c claiming billions of elements. Require the file to hold
     [24 header][c*elemsize data] exactly. rd>=24 here so the file is >=24. */
  { LARGE_INTEGER fsz; size_t esz=(t==-1)?sizeof(int):(t==-2)?sizeof(double):1;
    if(!GetFileSizeEx(fh,&fsz)) { K e=wferr(s); CloseHandle(fh); return e; }
    size_t avail=(size_t)fsz.QuadPart - 24;
    if(c > avail/esz) { CloseHandle(fh); return KERR_LENGTH; } }
  if(t==-1) len=c*sizeof(int);
  else if(t==-2) len=c*sizeof(double);
  else len=c*sizeof(char);
  /* span header+data (24+len); see the POSIX path for why the 24 must be in
     the mapping.  CreateFileMapping with maxsize 0 uses the file size, so a
     truncated/corrupt header that claims more than the file holds makes
     MapViewOfFile fail cleanly rather than fault on access. */
  /* NUL-terminate a char vector -- see the POSIX twin for the full reasoning.
     Every OTHER -3 in gk is terminated (tn case 3 allocates n+1 zeroed bytes)
     and fopen_/del_/rename_/3:/4:/8: all use px(x) as a C string, so a bare
     view breaks that invariant.  The view is FILE_MAP_COPY (copy-on-write), so
     writing the terminator is safe and never reaches disk -- PROVIDED it lands
     inside the last page holding file data.  When 24+len is an exact multiple
     of the page size that byte would start a page wholly past EOF, which
     faults on Windows just as it does on POSIX, so copy instead.  dwPageSize,
     not dwAllocationGranularity: the latter (64K) constrains view OFFSETS, not
     how far a view may be read -- and confusing the two is exactly what the
     POSIX twin has to defend against, since Cygwin/MSYS report the 64K
     granularity from sysconf(_SC_PAGESIZE). */
  { SYSTEM_INFO si; GetSystemInfo(&si);
    if(t==-3 && (24+len)%(size_t)si.dwPageSize==0) { CloseHandle(fh); return twocolon1(x); } }
  mh=CreateFileMappingA(fh,0,PAGE_WRITECOPY,0,0,0);
  if(!mh) { K e=wferr(s); CloseHandle(fh); return e; }
  v=MapViewOfFile(mh,FILE_MAP_COPY,0,0,24+len);   /* NOT 24+len+1: the mapping
                              object is sized to the file (maxsize 0), and
                              MapViewOfFile fails if asked for more.  The
                              terminator byte still lands in the last mapped
                              PAGE, whose tail past EOF is zero-filled and
                              writable under FILE_MAP_COPY. */
  if(!v) { K e=wferr(s); CloseHandle(mh); CloseHandle(fh); return e; }
  CloseHandle(mh);
  CloseHandle(fh);
  if(t==-3) ((char*)v)[24+len]=0;   /* same page as 24+len-1, checked above */
  r=tnv(-t,c,24+(char*)v);
  ((ko*)(b(48)&r))->m=1;
  n(r)=c;
  return r;
}
#else
static K onecolon1(K x) {
  K r;
  i32 fd,t,st,pad;
  u64 c;
  char *s,h[4];
  void *v;
  size_t len;
  ssize_t n;
  if(s(x)) return KERR_TYPE;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) return KERR_LENGTH;
  if(tx==4) s=sk(x);
  else if(tx==-3) s=px(x);
  else return KERR_TYPE;
  fd=open(s,O_RDONLY);
  if(fd==-1) return ferr(s,errno);
  size_t have=0;
  n=read(fd,h,4); if(n==-1) { K e=ferr(s,errno); close(fd); return e; } have+=(size_t)n;
  n=read(fd,&t,sizeof(i32)); if(n==-1) { K e=ferr(s,errno); close(fd); return e; } have+=(size_t)n;
  n=read(fd,&st,sizeof(i32)); if(n==-1) { K e=ferr(s,errno); close(fd); return e; } have+=(size_t)n;
  n=read(fd,&pad,sizeof(i32)); if(n==-1) { K e=ferr(s,errno); close(fd); return e; } have+=(size_t)n;
  n=read(fd,&c,sizeof(u64)); if(n==-1) { K e=ferr(s,errno); close(fd); return e; } have+=(size_t)n;
  /* A mappable vector is [24-byte header][data]; a shorter file -- including
     an empty one -- can only be a serialized atom/small object: hand it to 2:
     (matches the Windows path). Checked before the magic byte so a short file
     never parses uninitialized header fields. */
  if(have<24) { close(fd); return twocolon1(x); }
  if(h[0]!=3 && h[0]!=2) { close(fd); return kerror("header"); } /* v3 + v1's v2 (additive) */
  gk_ld_arr(&t,&t,1,sizeof(i32)); /* header is little-endian on disk */
  gk_ld_arr(&c,&c,1,sizeof(u64));
  if(t!=-1&&t!=-2&&t!=-3) { close(fd); return twocolon1(x); }
  /* Validate the on-disk count against the real file size BEFORE computing
     len -- the header is untrusted (a crafted or truncated file), and a huge
     c would (a) overflow c*elemsize to a small len, so mmap maps a tiny
     region while n(r)=c claims billions of elements (any use reads off the
     end -- a SEGV, and an out-of-bounds read of live memory before that), or
     (b) with no overflow, claim more data than the file holds (SIGBUS past
     EOF). The file is [24 header][c*elemsize data]; require exactly that.
     The divide avoids the multiply overflow; have>=24 here so fsz>=24. */
  { struct stat fst; size_t esz=(t==-1)?sizeof(int):(t==-2)?sizeof(double):1;
    if(fstat(fd,&fst)==-1) { K e=ferr(s,errno); close(fd); return e; }
    size_t avail=(size_t)fst.st_size - 24;
    if(c > avail/esz) { close(fd); return KERR_LENGTH; } }
  if(t==-1) len=c*sizeof(int);
  else if(t==-2) len=c*sizeof(double);
  else if(t==-3) len=c*sizeof(char);
  else return KERR_TYPE;
  /* the file is [24-byte header][len data]; the vector points at v+24, so the
     mapping must span header+data (24+len). Mapping only `len` left the tail
     24 bytes of data unmapped whenever len was page-aligned (big vectors) -> SEGV.
     __k frees this via munmap(k->v-24, 24+len) -- keep the two in lockstep. */
  /* Every OTHER -3 char vector in gk is NUL-terminated (tn case 3 allocates
     n+1 zeroed bytes), and code throughout treats px(x) on a -3 as a C string
     -- fopen_/fsize_/del_/rename_ and the 3:/4:/8: forms all do `s=px(x)`.
     A bare mmap pointer is the one producer that breaks that invariant: a
     4072-char file maps to exactly 24+4072 = one page, so strlen ran past the
     mapping and spliced adjacent heap bytes -- a live 0x7f.. pointer -- into
     the user-visible "File name too long" error, and a SIGSEGV is possible
     when the successor page is unmapped.
     Keep the zero copy: write the terminator into the PRIVATE mapping, which
     is safe whenever 24+len leaves at least one byte inside the final page
     (that byte is either real file data or kernel zero-fill, and the map is
     MAP_PRIVATE|PROT_WRITE so the store is copy-on-write and never reaches
     disk).  Only when 24+len lands exactly ON a page boundary would the
     terminator need a page wholly past EOF -- SIGBUS on touch -- so copy
     instead.  That is 1 length in PAGESIZE; zero-copy survives for the rest.
     Cap the reported size at 4096: Cygwin and MSYS (which take THIS branch --
     neither defines _WIN32) return the Windows ALLOCATION GRANULARITY (65536)
     from sysconf(_SC_PAGESIZE), not the memory-protection granularity, which
     is 4096 there as on every other x86-64 host.  A 24+len that is a multiple
     of 4096 but not of 65536 -- t/t780's 4072-char file is exactly that --
     then passed the test and faulted storing the terminator.  Testing against
     4096 is safe everywhere because every page size at or above it is a
     multiple of it (4K/16K/64K), so a true boundary is never missed; a smaller
     reported size is honoured as-is.  Cost: 1 length in 4096 copies rather
     than 1 in PAGESIZE. */
  { long pg=sysconf(_SC_PAGESIZE); size_t ps=(pg>0)?(size_t)pg:4096;
    if(ps>4096) ps=4096;
    if(t==-3 && (24+len)%ps==0) { close(fd); return twocolon1(x); } }
  v=mmap(0,24+len,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);   /* the terminator
                              byte at [24+len] is inside the last mapped page
                              (the page-aligned case was diverted above), so no
                              extra length is needed -- and asking for it would
                              diverge from __k's munmap(k->v-24, 24+nx*elem). */
  if(v==(void*)-1) { r=ferr(s,errno); close(fd); return r; }
  if(t==-3) ((char*)v)[24+len]=0;   /* same page as 24+len-1, checked above, so
                                       __k's munmap(v,24+len) still covers it */
  r=tnv(-t,c,24+(char*)v);
  ((ko*)(b(48)&r))->m=1;
  n(r)=c;
  if(GK_BIG_ENDIAN) { /* on-disk data is little-endian; swap mmap'd data in
                         place on BE (private+writable map). Compile-time
                         elided on LE, so zero-copy is preserved there. */
    size_t esz = (t==-1)?sizeof(i32) : (t==-2)?sizeof(double) : 1;
    if(esz>1) gk_ld_arr(24+(char*)v,24+(char*)v,c,esz);
  }
  close(fd);
  return r;
}
#endif

static K onecolon2(K a, K x) {
  K r=null,e,p,q,ff,*prk,*pak,*pxk;
  FILE *fp=0;
  size_t B=0,N=0,NN=0;
  u32 j,k,n;       /* field-level: j,k field index, n field count */
  u64 i,m,L=0;     /* row index/count and row width must not wrap at 2^32 */
  char *z,*pz,*z0=0,*ze,g;
  if(s(a)) return KERR_TYPE;
  if((ta==4&&!strlen(sk(a))) || (ta==-3&&!na)) return KERR_LENGTH;
  switch(ta) {
  case -3: case 4:
    if(ta!=-3&&ta!=4) { e=KERR_TYPE; goto cleanup; }
    EC(fopen_(a,"wb",&fp));
    r=bd_(x); EC(r);
    if(E(r)) { fclose(fp); e=r; goto cleanup; }
    e=fwclose_((void*)px(r),n(r),fp); fp=0;  /* consumes fp; catches disk full */
    _k(r); r=null;
    if(E(e)) goto cleanup;
    break;
  case 0:
    if(s(x)) { e=KERR_TYPE; goto cleanup; }
    if(na!=2) { e=KERR_LENGTH; goto cleanup; }
    PAK;
    if(s(pak[0])||T(pak[0])!=-3) { e=KERR_TYPE; goto cleanup; }
    if(s(pak[1])||T(pak[1])!=-1) { e=KERR_TYPE; goto cleanup; }
    if(n(pak[0])!=n(pak[1])) { e=KERR_LENGTH; goto cleanup; }
    p=pak[0]; q=pak[1];
    char *ppc=px(p); int *pqi=px(q);
    i(n(p),if(!strchr("cbsijef CS",ppc[i])) { e=KERR_TYPE; goto cleanup; })
    n=0;i(n(p),if(ppc[i]!=' ')++n)
    VSIZE((i32)n);

    for(u64 t= 0; t< n(p); ++t) {
      int w = pqi[t];
      switch (ppc[t]) {
      case 'c': case 'b': if(w!=1) { e = KERR_LENGTH; goto cleanup; } break;
      case 's': if(w!=2) { e = KERR_LENGTH; goto cleanup; } break;
      case 'i': case 'e': if(w!=4) { e = KERR_LENGTH; goto cleanup; } break;
      case 'j': case 'f': if(w!=8) { e = KERR_LENGTH; goto cleanup; } break;
      case 'C': case 'S': if(w<=0 || w==INT32_MAX) { e = KERR_LENGTH; goto cleanup; } break;
      case ' ': if(w<0 || w==INT32_MAX) { e = KERR_LENGTH; goto cleanup; } break;
      default: e=KERR_TYPE; goto cleanup;
      }
      if((u64)w>UINT64_MAX-L) { e=KERR_WSFULL; goto cleanup; }
      L+=(u64)w;
    }

    if(tx==0) { /* ("id";4 8)1:("b0";0;48) */
      PXK;
      if(nx!=3) { e=KERR_TYPE; goto cleanup; }
      if(s(pxk[0])||(T(pxk[0])!=-3 && T(pxk[0])!=3 && T(pxk[0])!=4)) { e=KERR_TYPE; goto cleanup; }
      /* offset/count types validated by slice_size_ */
      EC(slice_size_(pxk[1],&B));
      EC(slice_size_(pxk[2],&N));
      ff=pxk[0];
    }
    else ff=x;  /* ("id";4 8)1:"b0" */
    EC(fopen_(ff,"rb",&fp));
    EC(fsize_(ff,&NN));
    if(tx!=0) { B=0; N=NN; }
    //if(B+N>(size_t)NN) { e=KERR_LENGTH; goto cleanup; }
    if(N>NN || B>NN-N) { e = KERR_LENGTH; goto cleanup; }
    EC(vchk_(N));  /* not VLEN: its return would leave the stream open */
    z0=z=xmalloc(1+N); ze=z0+N;
    if(fseek_size_(fp,B)) { e=kerror("io"); goto cleanup; }
    if(fread(z,1,N,fp)!=N) {
      if(ferror(fp)) e=kerror("io");
      else e=KERR_LENGTH;
      goto cleanup;
    }
    if(!L) { e=KERR_LENGTH; goto cleanup; }
    if(N%L) { e=KERR_LENGTH; goto cleanup; }
    m=N/L;
    if(m>=(u64)VMAX) { e=KERR_WSFULL; goto cleanup; } /* row count -> column length */
    PRK(n);
    // ("cid S";1 4 8 4 5)1:("b2";22;66)
    for(i=0,j=0;i<n(p);i++) {
      if(ppc[i]=='c') prk[j++]=tn(3,m);
      else if(ppc[i]=='b') prk[j++]=tn(1,m);
      else if(ppc[i]=='s') prk[j++]=tn(1,m);
      else if(ppc[i]=='i') prk[j++]=tn(1,m);
      else if(ppc[i]=='j') prk[j++]=tn(8,m);
      else if(ppc[i]=='e') prk[j++]=tn(9,m);
      else if(ppc[i]=='f') prk[j++]=tn(2,m);
      else if(ppc[i]=='C') prk[j++]=tn(0,m);
      else if(ppc[i]=='S') prk[j++]=tn(4,m);
    }
    for(i=0;i<m;i++) {
      for(j=0,k=0;j<n(p);j++) {
        if(ppc[j]==' ') { z+=pqi[j]; continue; }
        K rk=prk[k++];
        if(ppc[j]=='c') {
          if(z+1>ze) { e=KERR_LENGTH; goto cleanup; }
          ((char*)px(rk))[i]=(char)*z;
        }
        else if(ppc[j]=='b') {
          if(z+1>ze) { e=KERR_LENGTH; goto cleanup; }
          ((i32*)px(rk))[i]=(char)*z;
        }
        else if(ppc[j]=='s') {
          if(z+sizeof(short)>ze) { e=KERR_LENGTH; goto cleanup; }
          short tmp; gk_ld_arr(&tmp, z, 1, sizeof(tmp)); ((i32*)px(rk))[i] = (i32)tmp;
        }
        else if(ppc[j]=='i') {
          if(z+sizeof(i32)>ze) { e=KERR_LENGTH; goto cleanup; }
          i32 tmp; gk_ld_arr(&tmp, z, 1, sizeof(tmp)); ((i32*)px(rk))[i] = tmp;
        }
        else if(ppc[j]=='j') {
          if(z+sizeof(i64)>ze) { e=KERR_LENGTH; goto cleanup; }
          i64 tmp; gk_ld_arr(&tmp, z, 1, sizeof(tmp)); ((i64*)px(rk))[i] = tmp;
        }
        else if(ppc[j]=='e') {
          if(z+sizeof(float)>ze) { e=KERR_LENGTH; goto cleanup; }
          float tmp; gk_ld_arr(&tmp, z, 1, sizeof(tmp)); ((float*)px(rk))[i] = tmp;
        }
        else if(ppc[j]=='f') {
          if(z+sizeof(double)>ze) { e=KERR_LENGTH; goto cleanup; }
          double tmp; gk_ld_arr(&tmp, z, 1, sizeof(tmp)); ((double*)px(rk))[i] = tmp;
        }
        else if(ppc[j]=='C') {
          if(z+pqi[j]>ze) { e=KERR_LENGTH; goto cleanup; }
          ((K*)px(rk))[i]=tnv(3,pqi[j],xmemdup0(z,pqi[j]));
        }
        else if(ppc[j]=='S') {
          if((z+pqi[j])>=ze+1) { e=KERR_LENGTH; goto cleanup; }
          g=z[pqi[j]];
          z[pqi[j]]=0;
          pz=z+strlen(z)-1; while(pz>z && isspace((unsigned char)*pz)) --pz; pz[1]=0;
          pz=z; while(isspace((unsigned char)*pz))++pz;
          ((char**)px(rk))[i]=sp(pz);
          z[pqi[j]]=g;
        }
        z+=pqi[j];
      }
    }
    break;
  case 3:
    if(s(x)) { e=KERR_TYPE; goto cleanup; }
    if(tx==0) { /* "c"1:("b3";0;48) */
      PXK;
      if(nx!=3) { e=KERR_TYPE; goto cleanup; }
      if(s(pxk[0])||(T(pxk[0])!=-3 && T(pxk[0])!=3 && T(pxk[0])!=4)) { e=KERR_TYPE; goto cleanup; }
      /* offset/count types validated by slice_size_ */
      EC(slice_size_(pxk[1],&B));
      EC(slice_size_(pxk[2],&N));
      ff=pxk[0];
    }
    else ff=x;  /* "c"1:"b3" */
    EC(fopen_(ff,"rb",&fp));
    EC(fsize_(ff,&NN));
    if(tx!=0) { B=0; N=NN; }
    //if(B+N>(size_t)NN) { e=KERR_LENGTH; goto cleanup; }
    if(N>NN || B>NN-N) { e = KERR_LENGTH; goto cleanup; }
    if(fseek_size_(fp,B)) { e=kerror("io"); goto cleanup; }
    if(ck(a)=='c') {
      EC(vchk_(N));  /* not VLEN: its return would leave the stream open */
      r=tn(3,N);
    }
    else if(ck(a)=='i') {
      if(N%sizeof(i32)) { e=KERR_LENGTH; goto cleanup; }
      else { EC(vchk_(N/sizeof(int))); r=tn(1,N/sizeof(int)); }
    }
    else if(ck(a)=='j') {
      if(N%sizeof(i64)) { e=KERR_LENGTH; goto cleanup; }
      else { EC(vchk_(N/sizeof(i64))); r=tn(8,N/sizeof(i64)); }
    }
    else if(ck(a)=='e') {
      if(N%sizeof(float)) { e=KERR_LENGTH; goto cleanup; }
      else { EC(vchk_(N/sizeof(float))); r=tn(9,N/sizeof(float)); }
    }
    else if(ck(a)=='f') {
      if(N%sizeof(double)) { e=KERR_LENGTH; goto cleanup; }
      else { EC(vchk_(N/sizeof(double))); r=tn(2,N/sizeof(double)); }
    }
    else { e=KERR_DOMAIN; goto cleanup; }
    if(fread((void*)px(r),1,N,fp)!=N) {
      if(ferror(fp)) e=kerror("io");
      else e=KERR_LENGTH;
      goto cleanup;
    }
    { /* file bytes are little-endian; swap to native on big-endian hosts */
      size_t esz = (ck(a)=='i'||ck(a)=='e') ? 4 : (ck(a)=='j'||ck(a)=='f') ? 8 : 1;
      if(esz>1) gk_ld_arr((void*)px(r),(void*)px(r),N/esz,esz);
    }
    break;
  default: r=KERR_TYPE;
  }
  if(fp) fclose(fp);
  xfree(z0);
  return r;
cleanup:
  if(fp) fclose(fp);
  xfree(z0);
  _k(r);
  return e;
}

K onecolon(K a, K x) {
  K r;
  if(a) r=onecolon2(a,x);
  else r=onecolon1(x);
  return r;
}

static K twocolon1(K x) {
  K r=0,e,p=0;
  FILE *fp=0;
  char *b=0;
  size_t n=0,bs=0;
  if(s(x)) return KERR_TYPE;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) return KERR_LENGTH;
  if(tx!=-3&&tx!=4) return KERR_TYPE;
  EC(fsize_(x,&bs));
  VLEN((i64)bs);
  EC(fopen_(x,"rb",&fp));
  e=readall_(fp,bs,&b,&n);
  fclose(fp);
  if(E(e)) return e;
  if(n<1 || (b[0]!=3 && b[0]!=2)) { xfree(b); return kerror("header"); } /* v3 + v1's v2 (additive) */
  p=tnv(3,n,b);
  r=db_(p);
  _k(p);
  return r;
cleanup:
  if(fp) fclose(fp);
  _k(r);
  return e;
}

/* Maximum valence of a 2:-linked external function.  linkcall() dispatches
   through a fixed switch (no libffi), so this bounds the arity it can call. */
#define LINK_MAXV 8

/* One function-pointer type per supported arity.  linkcall() memcpy's dlsym's
   void* into the right one and calls it -- memcpy is the one void*->function
   conversion ISO C allows, and using the exact type means no function-pointer
   cast (so neither -Wpedantic nor -Wcast-function-type fires). */
typedef K (*kf0)(void);
typedef K (*kf1)(K);
typedef K (*kf2)(K,K);
typedef K (*kf3)(K,K,K);
typedef K (*kf4)(K,K,K,K);
typedef K (*kf5)(K,K,K,K,K);
typedef K (*kf6)(K,K,K,K,K,K);
typedef K (*kf7)(K,K,K,K,K,K,K);
typedef K (*kf8)(K,K,K,K,K,K,K,K);

/* Pull a NUL-terminated C string out of a char-vector (-3), symbol (4), or
   char atom (3).  Returns a malloc'd copy the caller must xfree, or 0 on a
   type mismatch. */
static char* kcstr(K x) {
  if(s(x)) return 0;
  if(T(x)==4) return xstrdup(sk(x));
  if(T(x)==-3) { u64 n=nx; char *s=xmalloc(n+1); memcpy(s,px(x),n); s[n]=0; return s; }
  if(T(x)==3) { char *s=xmalloc(2); s[0]=(char)ck(x); s[1]=0; return s; }
  return 0;
}

#ifndef FUZZING
/* Open a shared object by exact path; returns an opaque handle, or 0. */
static void *linkdlopen(const char *p) {
#ifdef _WIN32
  return (void*)LoadLibraryA(p);
#else
  return dlopen(p,RTLD_NOW|RTLD_LOCAL); /* LOCAL: the .so still resolves gk's
    exported gk_* ABI, but its own symbols stay private (no collisions) */
#endif
}

/* Every handle linkdlopen hands back, so link_shutdown can close them */
static void **linkh; static u64 linkhn, linkhm;
static void linkreg(void *h) {
  if(linkhn==linkhm) { linkhm = linkhm ? linkhm*2 : 8; linkh = xrealloc(linkh,linkhm*sizeof(void*)); }
  linkh[linkhn++] = h;
}
#endif

/* Unlink every 2:-linked object, freeing the loader's per-library state.
   MUST run last, immediately before exit(): */
void link_shutdown(void) {
#ifndef FUZZING
  u64 j;
  for(j=0;j<linkhn;++j) {
#ifdef _WIN32
    FreeLibrary((HMODULE)linkh[j]);
#else
    dlclose(linkh[j]);
#endif
  }
  linkhn=linkhm=0; xfree(linkh); linkh=0;
#endif
}

/* f 2:(e;t) -- Link Object Code. */
static K twocolon2(K a, K x) {
#ifdef FUZZING
  (void)a; (void)x;
  return KERR_DOMAIN; /* no dlopen under the fuzzer (see fopen_ rationale) */
#else
  K r,*pxk,ke,kt;
  char *fn,*en;
  i32 val;
  void *h,*fp;
  if(s(a)||(ta!=-3&&ta!=4&&ta!=3)) return KERR_TYPE;
  if(T(x)!=0||s(x)||nx!=2) return KERR_TYPE; /* (e;t) */
  pxk=px(x); ke=pxk[0]; kt=pxk[1];
  if(s(kt)||T(kt)!=1) return KERR_TYPE;
  val=ik(kt);
  if(val<0||val>LINK_MAXV) return KERR_DOMAIN;
  fn=kcstr(a);  if(!fn) return KERR_TYPE;
  en=kcstr(ke); if(!en) { xfree(fn); return KERR_TYPE; }
  /* Resolve the library. A bare name with no path separator (e.g. "mylib.so")
     is, by a script's intent, the .so in the working directory -- but dlopen()/
     LoadLibrary search the system library path, NOT the cwd. So try "./<name>"
     first, then fall back to the bare name so a genuine system library (e.g.
     "libm.so.6") still resolves. A name that already carries a separator
     (relative-with-dir or absolute) is used verbatim. */
  h=0;
#ifdef _WIN32
  if(!strpbrk(fn,"/\\")) {
#else
  if(!strchr(fn,'/')) {
#endif
    size_t fl=strlen(fn);
    char *rel=xmalloc(fl+3);
    rel[0]='.'; rel[1]='/'; memcpy(rel+2,fn,fl+1);
    h=linkdlopen(rel);
    xfree(rel);
  }
  if(!h) h=linkdlopen(fn);
  if(!h) { xfree(fn); xfree(en); return KERR_DOMAIN; }
  linkreg(h); /* own the handle from here on -- every exit below is covered */
#ifdef _WIN32
  fp=(void*)(uintptr_t)GetProcAddress((HMODULE)h,en); /* func->object ptr via uintptr_t (ISO C) */
#else
  fp=dlsym(h,en);
#endif
  /* The handle stays open for the life of the process: a linked function can
     be called any time after `f 2: ...` returns, so the library must stay
     mapped.  K processes never unlink object code -- there is no user-visible
     unlink.  It IS closed at exit (link_shutdown, last thing before exit()),
     once no K value can reference it. */
  if(!fp) { xfree(fn); xfree(en); return KERR_DOMAIN; }
  r=tn(0,3);
  K *pf=px(r);
  pf[0]=tj((i64)(intptr_t)fp); /* function pointer */
  pf[1]=t(1,(u32)val);         /* valence */
  pf[2]=t(4,sp(en));           /* symbol name, for printing */
  r=st(0xdc,r);
  xfree(fn); xfree(en);
  return r;
#endif
}

/* Apply a 2:-linked function (subtype 0xdc).  x is a type-0 argument list
   (a 0x81 bracket plist or a plain list from `.`); each element is one
   borrowed argument.  Frees x before returning. */
K linkcall(K f, K x) {
  K r,*pf=px(f),*av;
  void *fp;
  kf0 g0;kf1 g1;kf2 g2;kf3 g3;kf4 g4;kf5 g5;kf6 g6;kf7 g7;kf8 g8;
  i32 val,argc;
  if(T(x)!=0 || (s(x) && s(x)!=0x81)) {
    _k(f); _k(x); return KERR_TYPE;
  }
  fp=(void*)(intptr_t)jk(pf[0]);
  val=ik(pf[1]);
  av=px(x);
  argc=(i32)nx;
  if(argc==1&&val==0&&(av[0]==null||av[0]==inull)) argc=0; /* g[] passes a lone nul */
  if(argc!=val) { _k(f); _k(x); return KERR_VALENCE; }
  switch(val) {
  case 0: memcpy(&g0,&fp,sizeof g0); r=g0(); break;
  case 1: memcpy(&g1,&fp,sizeof g1); r=g1(av[0]); break;
  case 2: memcpy(&g2,&fp,sizeof g2); r=g2(av[0],av[1]); break;
  case 3: memcpy(&g3,&fp,sizeof g3); r=g3(av[0],av[1],av[2]); break;
  case 4: memcpy(&g4,&fp,sizeof g4); r=g4(av[0],av[1],av[2],av[3]); break;
  case 5: memcpy(&g5,&fp,sizeof g5); r=g5(av[0],av[1],av[2],av[3],av[4]); break;
  case 6: memcpy(&g6,&fp,sizeof g6); r=g6(av[0],av[1],av[2],av[3],av[4],av[5]); break;
  case 7: memcpy(&g7,&fp,sizeof g7); r=g7(av[0],av[1],av[2],av[3],av[4],av[5],av[6]); break;
  case 8: memcpy(&g8,&fp,sizeof g8); r=g8(av[0],av[1],av[2],av[3],av[4],av[5],av[6],av[7]); break;
  default: _k(f); _k(x); return KERR_VALENCE;
  }
  _k(f); _k(x); /* frees the arg list and its (borrowed) elements */
  return r;
}

K twocolon(K a, K x) {
  K r;
  if(a) r=twocolon2(a,x);
  else r=twocolon1(x);
  return r;
}

static K fivecolon1(K x) {
  K r;
  char *prc;
  mreset();
  kprint_deep=0;
  const char *s=kprint_(x,"","","");
  if(kprint_deep) { kprint_deep=0; return KERR_STACK; }  /* an elided display would not round-trip */
  PRC(strlen(s));
  i(n(r),prc[i]=s[i])
  return r;
}

static K fivecolon2(K a, K x) {
  K r=0,e,p=0;
  FILE *fp=0;
  int t,st,pad;
  char h[4];
  size_t n,c=0;
  if(s(a)||(ta!=-3&&ta!=4)) return KERR_TYPE;
  if((ta==4&&!strlen(sk(a))) || (ta==-3&&!na)) return KERR_LENGTH;
  if(tx>0||s(x)) return KERR_TYPE;
  EC(fopen_(a,"ab+",&fp));
  fseek(fp,0,SEEK_END);
  if(ftell(fp)) {                /* was file opened or created? */
    fseek(fp,0,SEEK_SET);
    if(fread(&h,1,4,fp)!=4) {
      int ioe=ferror(fp);
      fclose(fp);
      if(ioe) return ferr("",errno);
      return KERR_LENGTH;
    }
    if(h[0]!=3 && h[0]!=2) { fclose(fp); return kerror("header"); } /* v3 + v1's v2 (additive) */
    if(fread(&t,sizeof(int),1,fp)!=1) {
      int ioe=ferror(fp);
      fclose(fp);
      if(ioe) return ferr("",errno);
      return KERR_LENGTH;
    }
    gk_ld_arr(&t,&t,1,sizeof(int)); /* header type is little-endian on disk */
    if(t>0) { fclose(fp); return KERR_TYPE; }
    if(t!=tx) { fclose(fp); return KERR_TYPE; }
    if(fread(&st,sizeof(int),1,fp)!=1) {
      int ioe=ferror(fp);
      fclose(fp);
      if(ioe) return ferr("",errno);
      return KERR_LENGTH;
    }
    if(fread(&pad,sizeof(int),1,fp)!=1) {
      int ioe=ferror(fp);
      fclose(fp);
      if(ioe) return ferr("",errno);
      return KERR_LENGTH;
    }
    if(fread(&c,sizeof(u64),1,fp)!=1) {
      int ioe=ferror(fp);
      fclose(fp);
      if(ioe) return ferr("",errno);
      return KERR_LENGTH;
    }
    gk_ld_arr(&c,&c,1,sizeof(u64)); /* element count is little-endian on disk */
    EC(vchk_(c));  /* not VLEN: its return would leave the stream open */
    p=bd_(x);
    if(E(p)) { e=p; goto cleanup; }
    fseek(fp,0,SEEK_END);
    /* append data; close+check catches disk full (p skips header,type,subtype,pad,count) */
    e=fwclose_(24+(char*)px(p),n(p)-24,fp); fp=0;
    if(E(e)) goto cleanup;
    EC(fopen_(a,"rb+",&fp));
    fseek(fp,sizeof(int)*4,SEEK_SET); /* skip header,type,subtype,pad */
    n=c+((tx>0||s(x))?1:nx);
    { u64 le_n; gk_st_arr(&le_n,&n,1,sizeof(u64)); fwrite(&le_n,sizeof(u64),1,fp); } /* update count (little-endian on disk) */
    e=fwclose_(0,0,fp); fp=0;
    if(E(e)) goto cleanup;
    /* `>=`, not `>`: at exactly INT32_MAX the i32 arm emits t(1,2147483647),
       which IS the 0I sentinel -- the same off-by-one the BIGV threshold had.
       Appending to a file whose count reached 2147483646 returned 0I instead
       of 2147483647, and the corollary is worse: VSIZE at :1055 then rejects
       that count forever, so the append that returns 0I is the one that makes
       the file permanently un-appendable.  BIGV is the shared spelling of this
       boundary, so use it rather than restating INT32_MAX-1. */
    r=n>(size_t)BIGV?tj((i64)n):t(1,n); /* big count: long atom, not i32-truncated */
  }
  else {
    p=bd_(x);
    if(E(p)) { e=p; goto cleanup; }
    e=fwclose_((char*)px(p),n(p),fp); fp=0;
    if(E(e)) goto cleanup;
    r=null;
  }
  _k(p);
  return r;
cleanup:
  if(fp) fclose(fp);
  _k(p);
  _k(r);
  return e;
}

K fivecolon(K a, K x) {
  K r;
  if(a) r=fivecolon2(a,x);
  else r=fivecolon1(x);
  return r;
}

static K sixcolon1(K x) {
  K r=0,e;
  FILE *fp=0;
  char *b=0;
  size_t n=0,bs=0;
  if(s(x)||(tx!=-3&&tx!=4)) return KERR_TYPE;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) return KERR_LENGTH;
  EC(fsize_(x,&bs));
  VLEN((i64)bs);
  EC(fopen_(x,"rb",&fp));
  e=readall_(fp,bs,&b,&n);
  fclose(fp);
  if(E(e)) return e;
  r=tnv(3,n,b);
  return r;
cleanup:
  if(fp) fclose(fp);
  _k(r);
  return e;
}

static K sixcolon2(K a, K x) {
  K *pak,e;
  char *pxc;
  FILE *fp=0;
  if(s(a)||(ta!=-3&&ta!=4&&ta!=0)) return KERR_TYPE;
  if(s(x)||tx!=-3) return KERR_TYPE;
  if((ta==4&&!strlen(sk(a))) || (ta==-3&&!na)) return KERR_LENGTH;
  if(!ta) { /* append */
    PAK;
    if(!na||s(pak[0])||(T(pak[0])!=-3&&T(pak[0])!=4)) return KERR_TYPE;
    EC(fopen_(pak[0],"ab",&fp));   /* binary: 6: writes raw bytes; text-mode "a"
                                      would CRLF-translate \n on Windows (the
                                      fresh-write path below already uses "wb") */
  }
  else EC(fopen_(a,"wb",&fp));
  PXC;
  fwrite(pxc,1,nx,fp);
  return fwclose_(0,0,fp);  /* flush+close; catch disk full */
cleanup:
  if(fp) fclose(fp);
  return e;
}

K sixcolon(K a, K x) {
  K r;
  if(a) r=sixcolon2(a,x);
  else r=sixcolon1(x);
  return r;
}

#ifdef FUZZING
K del_(K x) {
  if(s(x)||(tx!=4 && tx!=-3)) return KERR_TYPE;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) return KERR_LENGTH;
  return KERR_DOMAIN;
}
#else
K del_(K x) {
  K r=null;
  char *s;
  if(s(x)) return KERR_TYPE;
  if(tx==4) s=sk(x);
  else if(tx==-3) s=px(x);
  else return KERR_TYPE;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) return KERR_LENGTH;
  if((remove(s)==-1)) r=ferr(s,errno);
  return r;
}
#endif

#ifdef FUZZING
K rename_(K a, K x) {
  if(s(a)||(ta!=4 && ta!=-3)) return KERR_TYPE;
  if(s(x)||(tx!=4 && tx!=-3)) return KERR_TYPE;
  if((ta==4&&!strlen(sk(a))) || (ta==-3&&!na)) return KERR_LENGTH;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) return KERR_LENGTH;
  return KERR_DOMAIN;
}
#else
K rename_(K a, K x) {
  K r=null;
  char *p,*q;
  if(s(a)||s(x)) return KERR_TYPE;
  if(ta==4) p=sk(a);
  else if(ta==-3) p=px(a);
  else return KERR_TYPE;
  if(tx==4) q=sk(x);
  else if(tx==-3) q=px(x);
  else return KERR_TYPE;
  if((ta==4&&!strlen(sk(a))) || (ta==-3&&!na)) return KERR_LENGTH;
  if((tx==4&&!strlen(sk(x))) || (tx==-3&&!nx)) return KERR_LENGTH;
  if((rename(p,q)==-1)) {
#ifdef _WIN32
    char b[256]; strerror_s(b,sizeof(b),errno);
    r=kerror(b);
#else
    r=kerror(strerror(errno));
#endif
  }
  return r;
}
#endif

/* Growable byte buffer shared by the shell-capture implementations.  cap
   always includes room for the trailing NUL installed by shbuf_done(). */
typedef struct {
  size_t cap,n;
  char *p;
} shbuf;

static void shbuf_init(shbuf *b) {
  b->cap=32; b->n=0; b->p=xmalloc(b->cap);
}

static int shbuf_add(shbuf *b, const char *p, size_t n) {
  size_t need,nc;
  if(n>SIZE_MAX-b->n-1) return -1;
  need=b->n+n+1;
  if(need>b->cap) {
    nc=b->cap;
    while(nc<need) {
      if(nc>SIZE_MAX/2) { nc=need; break; }
      nc<<=1;
    }
    b->p=xrealloc(b->p,nc);
    b->cap=nc;
  }
  memcpy(b->p+b->n,p,n);
  b->n+=n;
  return 0;
}

static char *shbuf_done(shbuf *b) {
  b->p[b->n]=0;
  return b->p;
}

static void shbuf_drop(shbuf *b) {
  xfree(b->p); b->p=0; b->cap=b->n=0;
}

#ifdef _WIN32
static char* read_(HANDLE f) {
  shbuf b;
  char buf[1024];
  DWORD len;
  BOOL res;

  shbuf_init(&b);
  while(1) {
    res=ReadFile(f,buf,1024,&len,0);
    if(!res) {
      if(GetLastError()==ERROR_BROKEN_PIPE) break;
      shbuf_drop(&b);
      return 0;
    }
    if(!len) break;
    if(shbuf_add(&b,buf,(size_t)len)) { shbuf_drop(&b); return 0; }
  }
  return shbuf_done(&b);
}

typedef struct {
  HANDLE f;
  char *buf;
} shread;

static DWORD WINAPI shread_thread(LPVOID vp) {
  shread *r=(shread*)vp;
  r->buf=read_(r->f);
  return r->buf?0:1;
}

/* Anonymous Windows pipes do not support select/poll.  Drain one on a helper
   thread while this thread drains the other, otherwise a child that fills
   stderr before closing stdout (or vice versa) deadlocks the sequential
   ReadFile loops. */
static int read2_(HANDLE out, HANDLE err, char **bout, char **berr) {
  shread ro={out,0};
  HANDLE th=CreateThread(0,0,shread_thread,&ro,0,0);
  DWORD trc=1;
  if(!th) return -1;
  *berr=read_(err);
  WaitForSingleObject(th,INFINITE);
  GetExitCodeThread(th,&trc);
  CloseHandle(th);
  *bout=ro.buf;
  return (!*bout||!*berr||trc)?-1:0;
}

static K b3colon(K x) {
#ifdef FUZZING
  return null;
#else
  char *cmd;
  PROCESS_INFORMATION pi;
  STARTUPINFO si;
  BOOL res;

  if(s(x)||tx!=-3) return KERR_TYPE;
  if(!nx) return KERR_DOMAIN;

  ZeroMemory(&pi, sizeof(PROCESS_INFORMATION));
  ZeroMemory(&si, sizeof(STARTUPINFO));
  si.cb = sizeof(STARTUPINFO);

  cmd=xmalloc(nx+8);
  sprintf(cmd,"cmd /c ");
  size_t len = strlen(cmd);
  snprintf(cmd+len, nx+8-len, "%s", (char*)px(x));

  res=CreateProcess(0,
     cmd,  // command line
     0,    // process security attributes
     0,    // primary thread security attributes
     TRUE, // handles are inherited
     0,    // creation flags
     0,    // use parent's environment
     0,    // use parent's current directory
     &si,  // STARTUPINFO pointer
     &pi); // receives PROCESS_INFORMATION

  xfree(cmd);
  if(!res) return KERR_DOMAIN;

  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return null;
#endif
}

static K b4colon(K x) {
  K r;
#ifdef FUZZING
  K *prk;
  char *s="fuzz_sandbox_stubbed";
  PRK(1);
  prk[0]=tnv(3,strlen(s),xmemdup(s,1+strlen(s)));
  return r;
#else
  char *cmd,*buf1=0,*buf2=0;
  DWORD status;
  HANDLE out[2],err[2];
  PROCESS_INFORMATION pi;
  STARTUPINFO si;
  BOOL res;
  SECURITY_ATTRIBUTES sa;

  if(s(x)||tx!=-3) return KERR_TYPE;
  if(!nx) return KERR_DOMAIN;

  // Set the bInheritHandle flag so pipe handles are inherited.
  sa.nLength = sizeof(SECURITY_ATTRIBUTES);
  sa.bInheritHandle = TRUE;
  sa.lpSecurityDescriptor = 0;

  if(!CreatePipe(&out[0], &out[1], &sa, 0)) return KERR_DOMAIN;
  if(!SetHandleInformation(out[0], HANDLE_FLAG_INHERIT, 0)) {
    CloseHandle(out[0]); CloseHandle(out[1]); return KERR_DOMAIN;
  }
  if(!CreatePipe(&err[0], &err[1], &sa, 0)) {
    CloseHandle(out[0]); CloseHandle(out[1]); return KERR_DOMAIN;
  }
  if(!SetHandleInformation(err[0], HANDLE_FLAG_INHERIT, 0)) {
    CloseHandle(out[0]); CloseHandle(out[1]);
    CloseHandle(err[0]); CloseHandle(err[1]);
    return KERR_DOMAIN;
  }

  ZeroMemory(&pi, sizeof(PROCESS_INFORMATION));
  ZeroMemory(&si, sizeof(STARTUPINFO));
  si.cb = sizeof(STARTUPINFO);
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  si.hStdOutput = out[1];
  si.hStdError = err[1];
  si.dwFlags |= STARTF_USESTDHANDLES;

  cmd=xmalloc(nx+8);
  sprintf(cmd,"cmd /c ");
  size_t len = strlen(cmd);
  snprintf(cmd+len, nx+8-len, "%s", (char*)px(x));

  res=CreateProcess(0,
     cmd,  // command line
     0,    // process security attributes
     0,    // primary thread security attributes
     TRUE, // handles are inherited
     0,    // creation flags
     0,    // use parent's environment
     0,    // use parent's current directory
     &si,  // STARTUPINFO pointer
     &pi); // receives PROCESS_INFORMATION

  xfree(cmd);
  if(!res) {
    CloseHandle(out[0]); CloseHandle(out[1]);
    CloseHandle(err[0]); CloseHandle(err[1]);
    return KERR_DOMAIN;
  }

  CloseHandle(out[1]);
  CloseHandle(err[1]);
  if(read2_(out[0],err[0],&buf1,&buf2)) {
    CloseHandle(out[0]); CloseHandle(err[0]);
    TerminateProcess(pi.hProcess,127);
    WaitForSingleObject(pi.hProcess,INFINITE);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    xfree(buf1); xfree(buf2);
    return KERR_DOMAIN;
  }
  CloseHandle(out[0]); CloseHandle(err[0]);
  fprintf(stderr,"%s",buf2);
  WaitForSingleObject(pi.hProcess,INFINITE);
  if(!GetExitCodeProcess(pi.hProcess,&status)) status=(DWORD)-1;
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  if(status) { xfree(buf1); xfree(buf2); return KERR_DOMAIN; }
  r=ksplit(buf1,"\r\n");
  xfree(buf1);
  xfree(buf2);
  return r;
#endif
}

#define BUFSIZE 1024
static K b8colon(K x) {
  K r,*prk;
#ifdef FUZZING
  char *s="fuzz_sandbox_stubbed";
  PRK(3);
  prk[0]=t(1,0);
  prk[1]=tn(0,1); ((K*)px(prk[1]))[0]=tnv(3,strlen(s),xmemdup(s,1+strlen(s)));
  prk[2]=tn(0,0);
  return r;
#else
  char *cmd,*buf1=0,*buf2=0;
  DWORD status;
  HANDLE out[2],err[2];
  PROCESS_INFORMATION pi;
  STARTUPINFO si;
  BOOL res;
  SECURITY_ATTRIBUTES sa;

  if(s(x)||tx!=-3) return KERR_TYPE;
  if(!nx) return KERR_DOMAIN;

  // set the bInheritHandle flag so pipe handles are inherited.
  sa.nLength = sizeof(SECURITY_ATTRIBUTES);
  sa.bInheritHandle = TRUE;
  sa.lpSecurityDescriptor = 0;

  if(!CreatePipe(&out[0], &out[1], &sa, 0)) return KERR_DOMAIN;
  if(!CreatePipe(&err[0], &err[1], &sa, 0)) {
    CloseHandle(out[0]); CloseHandle(out[1]); return KERR_DOMAIN;
  }
  if(!SetHandleInformation(out[0], HANDLE_FLAG_INHERIT, 0) ||
     !SetHandleInformation(err[0], HANDLE_FLAG_INHERIT, 0)) {
    CloseHandle(out[0]); CloseHandle(out[1]);
    CloseHandle(err[0]); CloseHandle(err[1]);
    return KERR_DOMAIN;
  }

  ZeroMemory( &pi, sizeof(PROCESS_INFORMATION) );
  ZeroMemory( &si, sizeof(STARTUPINFO) );
  si.cb = sizeof(STARTUPINFO);
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  si.hStdError = err[1];
  si.hStdOutput = out[1];
  si.dwFlags |= STARTF_USESTDHANDLES;

  cmd=xmalloc(nx+8);
  sprintf(cmd,"cmd /c ");
  size_t len = strlen(cmd);
  snprintf(cmd+len, nx+8-len, "%s", (char*)px(x));

  res=CreateProcess(0,
     cmd,  // command line
     0,    // process security attributes
     0,    // primary thread security attributes
     TRUE, // handles are inherited
     0,    // creation flags
     0,    // use parent's environment
     0,    // use parent's current directory
     &si,  // STARTUPINFO pointer
     &pi); // receives PROCESS_INFORMATION

  xfree(cmd);
  if(!res) {
    CloseHandle(out[0]); CloseHandle(out[1]);
    CloseHandle(err[0]); CloseHandle(err[1]);
    return KERR_DOMAIN;
  }

  // close handles to the stdout pipe no longer needed by the child process
  CloseHandle(out[1]);
  CloseHandle(err[1]);

  if(read2_(out[0],err[0],&buf1,&buf2)) {
    CloseHandle(out[0]); CloseHandle(err[0]);
    TerminateProcess(pi.hProcess,127);
    WaitForSingleObject(pi.hProcess,INFINITE);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    xfree(buf1); xfree(buf2);
    return KERR_DOMAIN;
  }
  CloseHandle(out[0]); CloseHandle(err[0]);

  // close handles to the child process and its primary thread
  WaitForSingleObject(pi.hProcess,INFINITE);
  if(!GetExitCodeProcess(pi.hProcess, &status)) { status = (DWORD)-1; }
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);

  PRK(3);
  prk[0]=t(1,(u32)status);
  prk[1]=ksplit(buf1,"\r\n");
  prk[2]=ksplit(buf2,"\r\n");
  xfree(buf1);
  xfree(buf2);
  return r;
#endif
}
#else
/* Read one ready chunk.  EINTR is retried here so callers never mistake -1
   for a byte count (the old loop did, turning it into a huge size_t). */
static int shread_fd(int f, shbuf *b) {
  char buf[1024];
  ssize_t len;
  do len=read(f,buf,sizeof(buf)); while(len<0&&errno==EINTR);
  if(len<0) return -1;
  if(!len) return 0;
  return shbuf_add(b,buf,(size_t)len)?-1:1;
}

static char* read_(int f) {
  shbuf b;
  int rc;
  shbuf_init(&b);
  while((rc=shread_fd(f,&b))>0) {}
  if(rc<0) {
    shbuf_drop(&b);
    return 0;
  }
  return shbuf_done(&b);
}

/* Drain both child pipes concurrently.  Reading them sequentially is still a
   deadlock: while the parent waits for EOF on one pipe, the child may be
   blocked trying to make room in the other. */
static int read2_(int out, int err, char **bout, char **berr) {
  shbuf b[2];
  struct pollfd pfd[2]={{out,POLLIN,0},{err,POLLIN,0}};
  int open=2,rc;
  shbuf_init(&b[0]); shbuf_init(&b[1]);
  while(open) {
    do rc=poll(pfd,2,-1); while(rc<0&&errno==EINTR);
    if(rc<0) goto fail;
    for(int j=0;j<2;++j) {
      if(pfd[j].fd<0 || !(pfd[j].revents&(POLLIN|POLLHUP|POLLERR|POLLNVAL))) continue;
      rc=shread_fd(pfd[j].fd,&b[j]);
      if(rc<0) goto fail;
      if(!rc) { pfd[j].fd=-1; --open; }
    }
  }
  *bout=shbuf_done(&b[0]);
  *berr=shbuf_done(&b[1]);
  return 0;
fail:
  shbuf_drop(&b[0]); shbuf_drop(&b[1]);
  *bout=*berr=0;
  return -1;
}

#ifndef FUZZING
/* main() ignores SIGPIPE so IPC writes to a closed peer report an error
 * instead of terminating gk. That ignored disposition survives exec, unlike
 * a caught signal, so restore normal shell semantics explicitly. Also drop
 * listeners, client sockets, and any other non-standard descriptors inherited
 * across fork. */
static void shell_child_prep(void) {
  struct sigaction sa;
  memset(&sa,0,sizeof sa);
  sa.sa_handler=SIG_DFL;
  sigemptyset(&sa.sa_mask);
  if(sigaction(SIGPIPE,&sa,0)<0) _exit(127);
  ipc_close_inherited_fds(-1);
}
#endif

static K b3colon(K x) {
#ifdef FUZZING
  return null;
#else
  pid_t p;
  char *argv[4];
  if(s(x)||tx!=-3) return KERR_TYPE;
  if(!nx) return KERR_DOMAIN;
  argv[0]="bash";
  argv[1]="-c";
  argv[2]=xstrndup((char*)px(x),nx);
  argv[3]=0;
  /* Async shell children have no caller that can wait for them. Install the
   * same nonblocking reaper used by IPC fork mode before fork, so even a child
   * that exits immediately cannot be left as a zombie. */
  if(ipc_install_sigchld_reaper()<0) {
    xfree(argv[2]);
    return ferr("sigaction",errno);
  }
  p=fork();
  if(!p) {
    shell_child_prep();
    execvp(argv[0],argv);
    _exit(127);  /* exec failed: don't fall through into the interpreter */
  }
  xfree(argv[2]);
  if(p<0) return kerror("fork");
  return null;
#endif
}

static K b4colon(K x) {
  K r;
#ifdef FUZZING
  K *prk;
  char *s="fuzz_sandbox_stubbed";
  PRK(1);
  prk[0]=tnv(3,strlen(s),xmemdup(s,1+strlen(s)));
  return r;
#else
  pid_t p,w;
  char *argv[4],*buf=0;
  int out[2],status=0;
  if(s(x)||tx!=-3) return KERR_TYPE;
  if(!nx) return KERR_DOMAIN;
  if(pipe(out)) return kerror("pipe");
  argv[0]="bash";
  argv[1]="-c";
  argv[2]=xstrndup(px(x),nx);
  argv[3]=0;
  /* Block SIGCHLD across fork+waitpid so a SIGCHLD reaper installed
   * elsewhere (e.g. ipc.c's fork-mode listener) cannot race in and
   * reap our shell child before our explicit waitpid sees its status. */
  sigset_t blk, prev;
  sigemptyset(&blk); sigaddset(&blk, SIGCHLD);
  sigprocmask(SIG_BLOCK, &blk, &prev);
  p=fork();
  if(!p) { /* child */
    sigprocmask(SIG_SETMASK,&prev,0);
    close(out[0]);
    dup2(out[1],1);
    close(out[1]);
    shell_child_prep();
    execvp(argv[0],argv);
    _exit(127);  /* exec failed: terminate the child, don't run the interpreter */
  }
  if(p<0) {
    sigprocmask(SIG_SETMASK,&prev,0);
    close(out[0]); close(out[1]); xfree(argv[2]);
    return kerror("fork");
  }
  close(out[1]);
  buf=read_(out[0]);
  close(out[0]);
  do w=waitpid(p,&status,0); while(w<0&&errno==EINTR);
  sigprocmask(SIG_SETMASK, &prev, NULL);
  xfree(argv[2]);
  if(!buf || w<0) r=kerror("io");
  else r=(WIFEXITED(status)&&!WEXITSTATUS(status))?ksplit(buf,"\r\n"):KERR_DOMAIN;
  xfree(buf);
  return r;
#endif
}

static K b8colon(K x) {
  K r,*prk;
#ifdef FUZZING
  char *s="fuzz_sandbox_stubbed";
  PRK(3);
  prk[0]=t(1,0);
  prk[1]=tn(0,1); ((K*)px(prk[1]))[0]=tnv(3,strlen(s),xmemdup(s,1+strlen(s)));
  prk[2]=tn(0,0);
  return r;
#else
  pid_t p,w;
  char *argv[4],*buf1=0,*buf2=0;
  int out[2],err[2],status=0,rr;
  if(s(x)||tx!=-3) return KERR_TYPE;
  if(!nx) return KERR_DOMAIN;
  if(pipe(out)) return kerror("pipe");
  if(pipe(err)) { close(out[0]); close(out[1]); return kerror("pipe"); }
  argv[0]="bash";
  argv[1]="-c";
  argv[2]=xstrndup((char*)px(x),nx);
  argv[3]=0;
  /* See b4colon for why we block SIGCHLD across fork+waitpid. */
  sigset_t blk, prev;
  sigemptyset(&blk); sigaddset(&blk, SIGCHLD);
  sigprocmask(SIG_BLOCK, &blk, &prev);
  p=fork();
  if(!p) { /* child */
    sigprocmask(SIG_SETMASK,&prev,0);
    close(out[0]); close(err[0]);
    dup2(out[1],1); dup2(err[1],2);
    close(out[1]); close(err[1]);
    shell_child_prep();
    execvp(argv[0],argv);
    _exit(127);  /* exec failed: terminate the child, don't run the interpreter */
  }
  if(p<0) {
    sigprocmask(SIG_SETMASK,&prev,0);
    close(out[0]); close(out[1]); close(err[0]); close(err[1]);
    xfree(argv[2]);
    return kerror("fork");
  }
  close(out[1]); close(err[1]);
  rr=read2_(out[0],err[0],&buf1,&buf2);
  close(out[0]); close(err[0]);
  do w=waitpid(p,&status,0); while(w<0&&errno==EINTR);
  sigprocmask(SIG_SETMASK, &prev, NULL);
  xfree(argv[2]);
  if(rr<0 || w<0) {
    xfree(buf1); xfree(buf2);
    return kerror("io");
  }
  if(WIFEXITED(status)) status = WEXITSTATUS(status);
  else if(WIFSIGNALED(status)) status = 128 + WTERMSIG(status);
  else status = -1;
  PRK(3);
  prk[0]=t(1,(u32)status);
  prk[1]=ksplit(buf1,"\r\n");
  prk[2]=ksplit(buf2,"\r\n");
  xfree(buf1);
  xfree(buf2);
  return r;
#endif
}
#endif

/* `a` looks like (host;port): 2-elt mixed list of sym|chars + int atom. */
static int is_hostport(K a) {
  if(s(a) || ta != 0 || n(a) != 2) return 0;
  K *pk = px(a);
  K host = pk[0], port = pk[1];
  return !s(host) && (T(host)==4 || T(host)==-3)
      && !s(port) && T(port)==1;
}

/* monadic 3:
 *   3:(host;port)   -> ipc_open  (returns int handle)
 *   3:w             -> ipc_close (w is an int handle from a prior open)
 *   else            -> null      (existing nop) */
static K threecolon1(K x) {
  if(!s(x)&&tx==1) return ipc_close((int)ik(x));
  if(is_hostport(x)) return ipc_open(x);
  return null;
}

/* dyadic a 3: x
 *   ""        3: cmd -> b3colon (shell, existing)
 *   w         3: msg -> ipc_send_async (w is an int handle)
 *   (host;p)  3: msg -> ipc_open + ipc_send_async (handle stays open,
 *                       dedup'd next time; user closes via 3:h if wanted)
 *   else              -> null (existing nop) */
static K threecolon2(K a, K x) {
  if(!s(a)&&((ta==4&&sp("")==sk(a)) ||(ta==-3&&sp("")==sp(px(a))))) return b3colon(x);
  if(!s(a)&&ta==1) return ipc_send_async((int)ik(a), x);
  if(is_hostport(a)) {
    K h = ipc_open(a);
    if(E(h)) return h;
    return ipc_send_async((int)ik(h), x);
  }
  return null;
}

K threecolon(K a, K x) {
  K r;
#ifdef __EMSCRIPTEN__
  (void)a; (void)x; return null;
#endif
  if(a) r=threecolon2(a,x);
  else r=threecolon1(x);
  return r;
}

static K fourcolon1(K x) {
  K r=t(1,(u32)tx);
  if(ISF(x)) r=t(1,7);
  else if(0x80==s(x)) r=t(1,5);
  return r;
}

/* dyadic a 4: x
 *   ""        4: cmd -> b4colon (shell-with-output, existing)
 *   w         4: msg -> ipc_send_sync (blocks for response)
 *   (host;p)  4: msg -> ipc_open + ipc_send_sync (handle stays open,
 *                       dedup'd next time; user closes via 3:h if wanted)
 *   else              -> null (existing nop) */
static K fourcolon2(K a, K x) {
  if(!s(a)&&((ta==4&&sp("")==sk(a)) ||(ta==-3&&sp("")==sp(px(a))))) return b4colon(x);
  if(!s(a)&&ta==1) return ipc_send_sync((int)ik(a), x);
  if(is_hostport(a)) {
    K h = ipc_open(a);
    if(E(h)) return h;
    return ipc_send_sync((int)ik(h), x);
  }
  return null;
}

K fourcolon(K a, K x) {
  K r;
#ifdef __EMSCRIPTEN__
  if(a) { (void)x; return null; }
  return fourcolon1(x);
#endif
  if(a) r=fourcolon2(a,x);
  else r=fourcolon1(x);
  return r;
}

static K eightcolon1(K x) {
  (void)x; return KERR_VALENCE;
}

static K eightcolon2(K a, K x) {
  if(!s(a)&&((ta==4&&sp("")==sk(a)) ||(ta==-3&&sp("")==sp(px(a))))) return b8colon(x);
  return null;
}

K eightcolon(K a, K x) {
  K r;
#ifdef __EMSCRIPTEN__
  if(a) { (void)x; return null; }
  return eightcolon1(x);
#endif
  if(a) r=eightcolon2(a,x);
  else r=eightcolon1(x);
  return r;
}
