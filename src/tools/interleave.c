/*
**
**  interleave.c - join or split the DECserver 200 boot EPROM pair
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The 68000 reads the boot ROM sixteen bits at a time from two 8-bit
** EPROMs: 273E5 holds the even (high, D15-D8) bytes and 272E5 the odd
** (low, D7-D0) bytes.
**
** Usage: interleave join EVEN ODD OUT     make the 32 KB ROM image
**        interleave split ROM EVEN ODD    make the two EPROM images
**
*/

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int, char **);
static int join(const char *, const char *, const char *);
static int split(const char *, const char *, const char *);
static unsigned char *read_file(const char *, size_t *);
static int write_file(const char *, const unsigned char *, size_t);


int
main(int argc, char **argv)
{
  if (argc == 5 && strcmp(argv[1], "join") == 0)
    return(join(argv[2], argv[3], argv[4]));

  if (argc == 5 && strcmp(argv[1], "split") == 0)
    return(split(argv[2], argv[3], argv[4]));

  fprintf(stderr, "usage: interleave join EVEN ODD OUT\n"
	  "       interleave split ROM EVEN ODD\n");
  return(2);
}


/* Makes the ROM image from the two EPROM images */
static int
join(const char *even_path, const char *odd_path, const char *rom_path)
{
  unsigned char *even, *odd, *rom;
  size_t even_size, odd_size, i;
  int status;


  even = read_file(even_path, &even_size);

  if (even == NULL)
    return(1);

  odd = read_file(odd_path, &odd_size);

  if (odd == NULL)
    {
      free(even);
      return(1);
    }

  status = 1;
  rom = NULL;

  if (even_size != odd_size)
    fprintf(stderr, "interleave: EPROM sizes differ\n");
  else
    {
      rom = malloc(2 * even_size + 1);

      if (rom == NULL)
	fprintf(stderr, "interleave: out of memory\n");
      else
	{
	  for (i = 0; i < even_size; i++)
	    {
	      rom[2 * i] = even[i];
	      rom[2 * i + 1] = odd[i];
	    }

	  status = write_file(rom_path, rom, 2 * even_size);
	}
    }

  free(even);
  free(odd);
  free(rom);

  return(status);
}


/* Makes the two EPROM images from the ROM image */
static int
split(const char *rom_path, const char *even_path, const char *odd_path)
{
  unsigned char *rom, *even, *odd;
  size_t rom_size, i;
  int status;


  rom = read_file(rom_path, &rom_size);

  if (rom == NULL)
    return(1);

  even = malloc(rom_size / 2 + 1);
  odd = malloc(rom_size / 2 + 1);
  status = 1;

  if (even == NULL || odd == NULL)
    fprintf(stderr, "interleave: out of memory\n");
  else
    {
      for (i = 0; i < rom_size; i++)
	if (i % 2 == 0)
	  even[i / 2] = rom[i];
	else
	  odd[i / 2] = rom[i];

      status = write_file(even_path, even, (rom_size + 1) / 2);

      if (status == 0)
	status = write_file(odd_path, odd, rom_size / 2);
    }

  free(rom);
  free(even);
  free(odd);

  return(status);
}


/* Reads a whole file; prints a message and returns NULL on a failure */
static unsigned char *
read_file(const char *path, size_t *size)
{
  FILE *f;
  unsigned char *data, *bigger;
  size_t length, room;


  f = fopen(path, "rb");

  if (f == NULL)
    {
      fprintf(stderr, "interleave: %s: %s\n", path, strerror(errno));
      return(NULL);
    }

  length = 0;
  room = 65536;
  data = malloc(room);

  while (data != NULL)
    {
      length += fread(data + length, 1, room - length, f);

      if (length < room)
	break;

      room *= 2;
      bigger = realloc(data, room);

      if (bigger == NULL)
	free(data);

      data = bigger;
    }

  if (data == NULL)
    {
      fprintf(stderr, "interleave: out of memory\n");
      fclose(f);
      return(NULL);
    }

  if (ferror(f))
    {
      fprintf(stderr, "interleave: %s: read error\n", path);
      fclose(f);
      free(data);
      return(NULL);
    }

  fclose(f);
  *size = length;

  return(data);
}


/* Writes a whole file; returns 0, or 1 after a message */
static int
write_file(const char *path, const unsigned char *data, size_t size)
{
  FILE *f;


  f = fopen(path, "wb");

  if (f == NULL)
    {
      fprintf(stderr, "interleave: %s: %s\n", path, strerror(errno));
      return(1);
    }

  if (fwrite(data, 1, size, f) != size)
    {
      fprintf(stderr, "interleave: %s: write error\n", path);
      fclose(f);
      return(1);
    }

  if (fclose(f) != 0)
    {
      fprintf(stderr, "interleave: %s: %s\n", path, strerror(errno));
      return(1);
    }

  return(0);
}
