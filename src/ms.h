#ifndef MS_H
#define MS_H

#include <stddef.h>

int mprintf(const char *f,...);
size_t mlen(void);
int mgap(size_t at);
const char *mbuffer(void);
void mreset(void);
void mfree(void);

#endif /* MS_H */
