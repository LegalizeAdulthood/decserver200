/*
**
**  mop.c - ds200sim: the built-in MOP load host
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** A minimal MOP dump/load server (docs/mop.md) for the boot ROM.  It
** answers a REQUEST PROGRAM (code 8) sent to the load assistance
** multicast address AB-00-00-01-00-00 with an ASSISTANCE VOLUNTEER (code
** 3) from its own address.  When the unit then asks it directly, it sends
** the whole load file, header included, in MEMORY LOAD messages (code 2)
** of 1000 bytes to consecutive addresses, one for each REQUEST MEMORY
** LOAD (code 10), by load number, and ends the load with a PARAMETER LOAD
** WITH TRANSFER ADDRESS (code 0x14).  The load address and the transfer
** address come from the RSX task header of the file: the base address
** (the word at 0x08) less 0x200 is where the file's first byte goes, and
** the word at 0xe8 is the transfer address.  For PR0801ENG.SYS that is
** 0x1400 and 0x1600.  Every other frame is ignored.
**
*/

#include <stdlib.h>
#include <string.h>

#include "sim.h"

#define MOP_CHUNK               1000
#define MOP_REPLY_CYCLES        2000

#define MOP_MEMORY_LOAD         2
#define MOP_ASSISTANCE          3
#define MOP_REQUEST_PROGRAM     8
#define MOP_REQUEST_LOAD        10
#define MOP_PARAMETER_LOAD      0x14

int mop_init(const char *);
static void send_frame(const unsigned char *, unsigned char *, int);
static void send_chunk(const unsigned char *, int);
static void send_parameters(const unsigned char *, int);
void mop_frame(const unsigned char *, int);
void mop_report(void);

/* The load host's own Ethernet address */
static const unsigned char host_address[6] = {
  0xaa, 0x00, 0x04, 0x00, 0xfe, 0xfd
};

/* The load assistance multicast address */
static const unsigned char assistance[6] = {
  0xab, 0x00, 0x00, 0x01, 0x00, 0x00
};

static unsigned char *image;
static long image_size;
static uint32_t load_address, transfer_address;
static int chunks, sent, finished, loads;
static const char *image_path;


int
mop_init(const char *path)
{
  FILE *f;
  unsigned int base;


  image_path = path;
  f = fopen(path, "rb");

  if (f == NULL)
    {
      sim_message("cannot open the load file %s", path);
      return(-1);
    }

  fseek(f, 0, SEEK_END);
  image_size = ftell(f);
  fseek(f, 0, SEEK_SET);

  if (image_size < 0x200)
    {
      sim_message("%s: too short for a load image", path);
      fclose(f);
      return(-1);
    }

  image = malloc((size_t)image_size);

  if (image == NULL
      || fread(image, 1, (size_t)image_size, f) != (size_t)image_size)
    {
      sim_message("cannot read the load file %s", path);
      fclose(f);
      return(-1);
    }

  fclose(f);
  base = (unsigned int)image[0x08] | (unsigned int)image[0x09] << 8;
  transfer_address = (uint32_t)image[0xe8] | (uint32_t)image[0xe9] << 8;

  if (base < 0x600 || (base & 1) || transfer_address == 0
      || (transfer_address & 1))
    {
      sim_message("%s: no usable task header; loading at 0x1400, "
		  "starting at 0x1600", path);
      base = 0x1600;
      transfer_address = 0x1600;
    }

  load_address = base - 0x200;
  chunks = (int)((image_size + MOP_CHUNK - 1) / MOP_CHUNK);
  sent = -1;
  finished = 0;
  loads = 0;
  sim_verbose("MOP: serving %s (%ld bytes) at %06x, transfer address %06x, "
	      "from %02x-%02x-%02x-%02x-%02x-%02x", path, image_size,
	      load_address, transfer_address, host_address[0],
	      host_address[1], host_address[2], host_address[3],
	      host_address[4], host_address[5]);

  return(0);
}


/*
** Sends a MOP message (code and fields in message, length bytes) to the
** unit; it arrives after a short delay.
*/
static void
send_frame(const unsigned char *to, unsigned char *message, int length)
{
  unsigned char frame[NET_FRAME_MAX];
  int total;


  memcpy(frame, to, 6);
  memcpy(frame + 6, host_address, 6);
  frame[12] = 0x60;
  frame[13] = 0x01;
  frame[14] = (unsigned char)length;
  frame[15] = (unsigned char)(length >> 8);
  memcpy(frame + 16, message, (size_t)length);
  total = 16 + length;

  while (total < 60)
    frame[total++] = 0;

  net_deliver(frame, total, cpu_now() + MOP_REPLY_CYCLES);
}


/* MEMORY LOAD: chunk n of the file */
static void
send_chunk(const unsigned char *to, int n)
{
  unsigned char message[6 + MOP_CHUNK];
  uint32_t addr;
  long offset, count;


  offset = (long)n *MOP_CHUNK;
  count = image_size - offset;

  if (count > MOP_CHUNK)
    count = MOP_CHUNK;

  addr = load_address + (uint32_t)offset;
  message[0] = MOP_MEMORY_LOAD;
  message[1] = (unsigned char)n;
  message[2] = (unsigned char)addr;
  message[3] = (unsigned char)(addr >> 8);
  message[4] = (unsigned char)(addr >> 16);
  message[5] = (unsigned char)(addr >> 24);
  memcpy(message + 6, image + offset, (size_t)count);
  send_frame(to, message, 6 + (int)count);
  sent = n;
}


/* PARAMETER LOAD WITH TRANSFER ADDRESS: no parameters, then the address */
static void
send_parameters(const unsigned char *to, int n)
{
  unsigned char message[7];


  message[0] = MOP_PARAMETER_LOAD;
  message[1] = (unsigned char)n;
  message[2] = 0;
  message[3] = (unsigned char)transfer_address;
  message[4] = (unsigned char)(transfer_address >> 8);
  message[5] = (unsigned char)(transfer_address >> 16);
  message[6] = (unsigned char)(transfer_address >> 24);
  send_frame(to, message, 7);
  sent = n;
}


/* A frame from the unit */
void
mop_frame(const unsigned char *frame, int length)
{
  unsigned char message[16];
  const unsigned char *from;
  int code, number;


  if (length < 17 || frame[12] != 0x60 || frame[13] != 0x01)
    return;

  from = frame + 6;
  code = frame[16];

  if (code == MOP_REQUEST_PROGRAM)
    {
      if (memcmp(frame, assistance, 6) == 0)
	{
	  sim_verbose("MOP: REQUEST PROGRAM from "
		      "%02x-%02x-%02x-%02x-%02x-%02x; volunteering",
		      from[0], from[1], from[2], from[3], from[4], from[5]);
	  message[0] = MOP_ASSISTANCE;
	  send_frame(from, message, 1);
	}
      else if (memcmp(frame, host_address, 6) == 0)
	{
	  sim_verbose("MOP: loading %s", image_path);
	  loads++;
	  finished = 0;
	  send_chunk(from, 0);
	}

      return;
    }

  if (code != MOP_REQUEST_LOAD || length < 19
      || memcmp(frame, host_address, 6) != 0 || sent < 0)
    return;

  number = frame[17];

  if (number == ((sent + 1) & 0xff))
    {
      if (sent + 1 < chunks)
	send_chunk(from, sent + 1);
      else if (sent + 1 == chunks)
	send_parameters(from, sent + 1);
      else if (!finished)
	{
	  finished = 1;
	  sim_verbose("MOP: load complete");
	}
    }
  else if (number == (sent & 0xff) && sent <= chunks)
    {
      sim_verbose("MOP: load %d requested again", number);

      if (sent < chunks)
	send_chunk(from, sent);
      else
	send_parameters(from, sent);
    }
}


void
mop_report(void)
{
  sim_verbose("MOP: %d load(s) started, the last %s", loads,
	      finished ? "complete" : "not complete");
}
