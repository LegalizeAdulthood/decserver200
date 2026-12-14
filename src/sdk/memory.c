/*
**
**  memory.c - memcpy(), memmove(), memset() and memcmp()
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** GCC may call these even in freestanding code, for structure copies and
** for loops it recognizes, so the library must have them.  They are
** simple byte loops, with a word loop for copies whose source and
** destination are both even.
**
*/

#include "ds200/ds200.h"

/* Keeps GCC from turning these loops into calls to these functions */
#pragma GCC optimize ("no-tree-loop-distribute-patterns")

void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);


void *
memcpy(void *destination, const void *source, size_t length)
{
  unsigned char *d;
  const unsigned char *s;
  unsigned short *dw;
  const unsigned short *sw;


  d = destination;
  s = source;

  if (!(((unsigned long)d | (unsigned long)s) & 1))
    {
      dw = (unsigned short *)d;
      sw = (const unsigned short *)s;

      while (length >= 2)
	{
	  *dw++ = *sw++;
	  length -= 2;
	}

      d = (unsigned char *)dw;
      s = (const unsigned char *)sw;
    }

  while (length > 0)
    {
      *d++ = *s++;
      length--;
    }

  return(destination);
}


void *
memmove(void *destination, const void *source, size_t length)
{
  unsigned char *d;
  const unsigned char *s;


  d = destination;
  s = source;

  if (d <= s || d >= s + length)
    return(memcpy(destination, source, length));

  d += length;
  s += length;

  while (length > 0)
    {
      *--d = *--s;
      length--;
    }

  return(destination);
}


void *
memset(void *destination, int value, size_t length)
{
  unsigned char *d;


  d = destination;

  while (length > 0)
    {
      *d++ = (unsigned char)value;
      length--;
    }

  return(destination);
}


int
memcmp(const void *a, const void *b, size_t length)
{
  const unsigned char *p, *q;


  p = a;
  q = b;

  while (length > 0)
    {
      if (*p != *q)
	return(*p - *q);

      p++;
      q++;
      length--;
    }

  return(0);
}
