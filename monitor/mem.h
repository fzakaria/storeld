/*
 * memset, memcpy and memcmp. A freestanding compiler still emits calls
 * to the first two, for a struct initialiser or a struct copy, so the
 * monitor has to bring its own.
 */
#ifndef MONITOR_MEM_H
#define MONITOR_MEM_H

void *memset(void *to, int value, unsigned long len);
void *memcpy(void *to, const void *from, unsigned long len);
int memcmp(const void *a, const void *b, unsigned long len);

#endif
