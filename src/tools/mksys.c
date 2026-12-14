/*
**
**  mksys.c - make a DECserver 200 load image from a program
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** Puts the 512-byte image header of PR0801ENG.SYS in front of a program
** linked at 0x1600 (a raw binary from objcopy), so that a load host that
** serves PR0801ENG.SYS serves the program the same way.  The header is an
** RSX-11 task image label block with little-endian words; only these
** fields are set (all others are zero, as in PR0801ENG.SYS):
**
**   0x00  task name, two RAD50 words
**   0x04  partition name, two RAD50 words ("SYSTEM")
**   0x08  base address, 0x1600
**   0x0a  0xffff, 0x0c 0xffff (highest addresses, as in PR0801ENG.SYS)
**   0x0e  load size and 0x10 maximum size, in 64-byte blocks
**   0x14  0x0101 (one window, system id 1)
**   0x18  0x4040 (flags)
**   0x1a  date: year - 1900, month, day
**   0xe8  transfer address
**   0xf0  1
**
** The file is padded with zeros to a multiple of 512 bytes.  The boot ROM
** itself ignores the header; it loads the whole file at 0x1400 and starts
** at the transfer address given by the load host.
**
*/

#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HEADER_SIZE     512
#define BASE            0x1600

int main(int, char **);
static void usage(FILE *);
static int parse_hex(const char *, unsigned long, unsigned long *);
static int parse_date(const char *, int *, int *, int *);
static int rad50(const char *, unsigned int *);
static void put_word(unsigned char *, unsigned int, unsigned long);
static unsigned char *read_file(const char *, size_t *);

static const char rad50_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ$.%0123456789";

static const struct option long_options[] = {
  {"name", required_argument, NULL, 'n'},
  {"transfer", required_argument, NULL, 't'},
  {"date", required_argument, NULL, 'd'},
  {"size", required_argument, NULL, 's'},
  {"help", no_argument, NULL, 'h'},
  {NULL, 0, NULL, 0}
};


int
main(int argc, char **argv)
{
  const char *name, *size_arg, *date_arg;
  unsigned char header[HEADER_SIZE], pad[HEADER_SIZE], *body;
  unsigned int name_words[2], partition_words[2];
  unsigned long transfer, size, blocks;
  size_t body_size, pad_size;
  int opt, year, month, day;
  time_t now;
  struct tm *today;
  FILE *out;


  name = "DS2$WR";
  size_arg = NULL;
  date_arg = NULL;
  transfer = BASE;

  while (1)
    {
      opt = getopt_long(argc, argv, "n:t:d:s:h", long_options, NULL);

      if (opt == -1)
	break;

      switch (opt)
	{
	case 'n':
	  name = optarg;
	  break;

	case 't':
	  if (parse_hex(optarg, 0xffff, &transfer) != 0)
	    {
	      fprintf(stderr, "mksys: bad transfer address \"%s\"\n", optarg);
	      return(2);
	    }
	  break;

	case 'd':
	  date_arg = optarg;
	  break;

	case 's':
	  size_arg = optarg;
	  break;

	case 'h':
	  usage(stdout);
	  return(0);

	default:
	  usage(stderr);
	  return(2);
	}
    }

  if (argc - optind != 2)
    {
      usage(stderr);
      return(2);
    }

  if (date_arg != NULL)
    {
      if (parse_date(date_arg, &year, &month, &day) != 0)
	{
	  fprintf(stderr, "mksys: bad date \"%s\" (YYYY-MM-DD)\n", date_arg);
	  return(2);
	}
    }
  else
    {
      now = time(NULL);
      today = localtime(&now);
      year = today->tm_year + 1900;
      month = today->tm_mon + 1;
      day = today->tm_mday;
    }

  if (rad50(name, name_words) != 0 || rad50("SYSTEM", partition_words) != 0)
    return(2);

  body = read_file(argv[optind], &body_size);

  if (body == NULL)
    return(1);

  if (size_arg != NULL)
    {
      if (parse_hex(size_arg, 0xffff * 64UL, &size) != 0)
	{
	  fprintf(stderr, "mksys: bad size \"%s\"\n", size_arg);
	  free(body);
	  return(2);
	}
    }
  else
    size = body_size;

  blocks = (size + 63) / 64;

  if (blocks > 0xffff)
    {
      fprintf(stderr, "mksys: %s is too large\n", argv[optind]);
      free(body);
      return(1);
    }

  memset(header, 0, sizeof(header));
  memset(pad, 0, sizeof(pad));
  put_word(header, 0x00, name_words[0]);
  put_word(header, 0x02, name_words[1]);
  put_word(header, 0x04, partition_words[0]);
  put_word(header, 0x06, partition_words[1]);
  put_word(header, 0x08, BASE);
  put_word(header, 0x0a, 0xffff);
  put_word(header, 0x0c, 0xffff);
  put_word(header, 0x0e, blocks);
  put_word(header, 0x10, blocks);
  put_word(header, 0x14, 0x0101);
  put_word(header, 0x18, 0x4040);
  put_word(header, 0x1a, (unsigned long)(year - 1900));
  put_word(header, 0x1c, (unsigned long)month);
  put_word(header, 0x1e, (unsigned long)day);
  put_word(header, 0xe8, transfer);
  put_word(header, 0xf0, 1);
  pad_size = (HEADER_SIZE - body_size % HEADER_SIZE) % HEADER_SIZE;
  out = fopen(argv[optind + 1], "wb");

  if (out == NULL)
    {
      fprintf(stderr, "mksys: %s: %s\n", argv[optind + 1], strerror(errno));
      free(body);
      return(1);
    }

  if (fwrite(header, 1, HEADER_SIZE, out) != HEADER_SIZE
      || fwrite(body, 1, body_size, out) != body_size
      || fwrite(pad, 1, pad_size, out) != pad_size || fclose(out) != 0)
    {
      fprintf(stderr, "mksys: %s: write error\n", argv[optind + 1]);
      free(body);
      return(1);
    }

  free(body);

  return(0);
}


static void
usage(FILE *f)
{
  fprintf(f,
	  "Usage: mksys [options] BINARY OUTPUT\n"
	  "  -n, --name NAME          the task name, up to 6 RAD50 "
	  "characters\n"
	  "  -t, --transfer ADDR      the transfer address (hex, default "
	  "1600)\n"
	  "  -d, --date YYYY-MM-DD    the date in the header (default "
	  "today)\n"
	  "  -s, --size BYTES         the load size (hex; default the "
	  "binary's size)\n" "  -h, --help               show this help\n");
}


/* Parses a hexadecimal number, with or without 0x, of at most max */
static int
parse_hex(const char *text, unsigned long max, unsigned long *value)
{
  char *end;


  if (!isxdigit((unsigned char)text[0]))
    return(-1);

  errno = 0;
  *value = strtoul(text, &end, 16);

  if (errno != 0 || *end != '\0' || *value > max)
    return(-1);

  return(0);
}


/* Parses a date in the form YYYY-MM-DD, from 1900 on */
static int
parse_date(const char *text, int *year, int *month, int *day)
{
  static const int days[] =
    { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  int i, last;


  if (strlen(text) != 10 || text[4] != '-' || text[7] != '-')
    return(-1);

  for (i = 0; i < 10; i++)
    if (i != 4 && i != 7 && !isdigit((unsigned char)text[i]))
      return(-1);

  *year = atoi(text);
  *month = atoi(text + 5);
  *day = atoi(text + 8);

  if (*year < 1900 || *month < 1 || *month > 12)
    return(-1);

  last = days[*month - 1];

  if (*month == 2
      && (*year % 4 == 0 && (*year % 100 != 0 || *year % 400 == 0)))
    last = 29;

  if (*day < 1 || *day > last)
    return(-1);

  return(0);
}


/* Encodes up to six characters, space-padded, as two RAD50 words */
static int
rad50(const char *text, unsigned int *words)
{
  const char *found;
  unsigned int value;
  size_t length;
  int i, j, ch;


  length = strlen(text);

  for (i = 0; i < 2; i++)
    {
      value = 0;

      for (j = 0; j < 3; j++)
	{
	  ch = ' ';

	  if ((size_t)(3 * i + j) < length)
	    ch = toupper((unsigned char)text[3 * i + j]);

	  found = ch == '\0' ? NULL : strchr(rad50_chars, ch);

	  if (found == NULL)
	    {
	      fprintf(stderr, "mksys: '%c' is not a RAD50 character\n", ch);
	      return(-1);
	    }

	  value = value * 40 + (unsigned int)(found - rad50_chars);
	}

      words[i] = value;
    }

  return(0);
}


/* Stores a little-endian 16-bit word */
static void
put_word(unsigned char *buffer, unsigned int offset, unsigned long value)
{
  buffer[offset] = value & 0xff;
  buffer[offset + 1] = (value >> 8) & 0xff;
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
      fprintf(stderr, "mksys: %s: %s\n", path, strerror(errno));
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
      fprintf(stderr, "mksys: out of memory\n");
      fclose(f);
      return(NULL);
    }

  if (ferror(f))
    {
      fprintf(stderr, "mksys: %s: read error\n", path);
      fclose(f);
      free(data);
      return(NULL);
    }

  fclose(f);
  *size = length;

  return(data);
}
