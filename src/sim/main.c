/*
**
**  main.c - ds200sim: options, set-up and the main loop
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** ds200sim simulates a DECserver 200: it runs the original boot ROM and,
** loaded over its simulated Ethernet, the system image.  The options are
** described by --help, in docs/ds200sim-manual.pdf, ds200sim(1) and
** docs/simulator.md; a --config file holds the same long options, one per
** line.  The main loop runs the CPU in short
** slices, brings the devices up to the simulated time after each, and
** every simulated millisecond moves data to and from the host, reports
** the LEDs, watches for a halted boot ROM, keeps to wall-clock time with
** --realtime, and stops at the time limit.
**
*/

#define _DEFAULT_SOURCE

#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "sim.h"
#include "../version.h"
#include "imagedir.h"

#define SLICE_CYCLES    128
#define POLL_CYCLES     10000
#define LED_CYCLES      500000

enum
{
  OPT_ROM_EVEN = 256, OPT_ROM_ODD, OPT_NVRAM, OPT_ETHERNET, OPT_MEMORY,
  OPT_ROUTER, OPT_DEC423, OPT_MFG_MODE, OPT_RESET_SWITCH, OPT_NETWORK,
  OPT_LOAD, OPT_CONSOLE, OPT_PORT, OPT_NO_HEARTBEAT, OPT_NO_MODEM,
  OPT_FAULT, OPT_LEDS, OPT_REALTIME, OPT_TRACE, OPT_TRACE_FROM, OPT_LOG,
  OPT_CYCLES, OPT_SECONDS, OPT_KEEP_RUNNING, OPT_CONFIG, OPT_HELP,
  OPT_VERSION, OPT_DUMP, OPT_NOISE
};

int main(int, char **);
static void usage(FILE *);
static char *default_file(const char *);
static int parse_ethernet(const char *, unsigned char *);
static int parse_decimal(const char *, uint64_t *);
static int parse_number(const char *, uint64_t *);
static int handle_option(int, const char *);
static int parse_args(int, char **);
static int read_config(const char *);
static void on_signal(int);
static int halted_at(uint32_t);
static void pace(uint64_t, struct timespec *);
static int console_port(void);
static void report_selftest(void);
static void dump_memory(void);
void sim_message(const char *, ...);
void sim_verbose(const char *, ...);
void sim_quit(int);

struct sim_config sim_cfg;
FILE *sim_log;

static volatile sig_atomic_t quit_flag;
static int exit_status, console_backend;
static struct sim_line_spec console_spec;
static int port_given[8];
static uint32_t dump_addr, dump_length;
static int memory_given;

static const struct option long_options[] = {
  {"rom-even", required_argument, NULL, OPT_ROM_EVEN},
  {"rom-odd", required_argument, NULL, OPT_ROM_ODD},
  {"nvram", required_argument, NULL, OPT_NVRAM},
  {"ethernet", required_argument, NULL, OPT_ETHERNET},
  {"memory", required_argument, NULL, OPT_MEMORY},
  {"router", no_argument, NULL, OPT_ROUTER},
  {"dec423", no_argument, NULL, OPT_DEC423},
  {"mfg-mode", no_argument, NULL, OPT_MFG_MODE},
  {"reset-switch", no_argument, NULL, OPT_RESET_SWITCH},
  {"network", required_argument, NULL, OPT_NETWORK},
  {"load", required_argument, NULL, OPT_LOAD},
  {"network-noise", required_argument, NULL, OPT_NOISE},
  {"console", required_argument, NULL, OPT_CONSOLE},
  {"port", required_argument, NULL, OPT_PORT},
  {"no-heartbeat", no_argument, NULL, OPT_NO_HEARTBEAT},
  {"no-modem-signals", no_argument, NULL, OPT_NO_MODEM},
  {"fault", required_argument, NULL, OPT_FAULT},
  {"leds", no_argument, NULL, OPT_LEDS},
  {"realtime", no_argument, NULL, OPT_REALTIME},
  {"trace", required_argument, NULL, OPT_TRACE},
  {"trace-from", required_argument, NULL, OPT_TRACE_FROM},
  {"log", required_argument, NULL, OPT_LOG},
  {"verbose", no_argument, NULL, 'v'},
  {"cycles", required_argument, NULL, OPT_CYCLES},
  {"seconds", required_argument, NULL, OPT_SECONDS},
  {"keep-running", no_argument, NULL, OPT_KEEP_RUNNING},
  {"dump", required_argument, NULL, OPT_DUMP},
  {"config", required_argument, NULL, OPT_CONFIG},
  {"help", no_argument, NULL, OPT_HELP},
  {"version", no_argument, NULL, OPT_VERSION},
  {NULL, 0, NULL, 0}
};

/* The injected faults, by name */
static const struct
{
  const char *name;
  int bit;
} faults[] = {
  {"prom-checksum", FAULT_PROM_CHECKSUM},
  {"rom-crc", FAULT_ROM_CRC},
  {"no-transceiver", FAULT_NO_TRANSCEIVER},
  {"no-heartbeat", FAULT_NO_HEARTBEAT},
  {"tick-timer", FAULT_TICK_TIMER},
  {"nvram-checksum", FAULT_NVRAM_CHECKSUM},
  {NULL, 0}
};

/* The boot ROM's hang loops after a failure */
static const struct
{
  uint32_t pc;
  const char *what;
} hangs[] = {
  {0x180034, "address error during the self tests"},
  {0x180046, "illegal instruction during the self tests"},
  {0x180048, "the CPU register test (01) failed"},
  {0x18005a, "unexpected exception during the self tests"},
  {0x18005c, "a self test failed"},
  {0x18005e, "manufacturing mode with a failure logged"},
  {0, NULL}
};


int
main(int argc, char **argv)
{
  struct timespec wall_start;
  uint64_t now, next_poll, next_led;
  uint32_t pc, last_pc;
  int i, port, halt;


  sim_cfg.rom_even = default_file("273E5.BIN");
  sim_cfg.rom_odd = default_file("272E5.BIN");
  sim_cfg.load_path = default_file("PR0801ENG.SYS");
  sim_cfg.memory_kb = 384;
  sim_cfg.heartbeat = 1;
  sim_cfg.modem_signals = 1;
  sim_cfg.exit_on_halt = 1;
  sim_cfg.network = NET_NONE;
  memcpy(sim_cfg.ethernet, "\x08\x00\x2b\x1d\x20\x01", 6);
  console_backend = 1;
  console_spec.kind = LINE_STDIO;

  for (i = 1; i < argc; i++)
    {
      if (strcmp(argv[i], "--config") == 0 && i + 1 < argc)
	{
	  if (read_config(argv[i + 1]))
	    return(EXIT_SIM_USAGE);
	}
      else if (strncmp(argv[i], "--config=", 9) == 0)
	if (read_config(argv[i] + 9))
	  return(EXIT_SIM_USAGE);
    }

  if (parse_args(argc, argv))
    return(EXIT_SIM_USAGE);

  if (sim_cfg.router && !memory_given)
    sim_cfg.memory_kb = 512;

  if (sim_cfg.log_path != NULL)
    {
      sim_log = fopen(sim_cfg.log_path, "w");

      if (sim_log == NULL)
	{
	  fprintf(stderr, "ds200sim: cannot create %s: %s\n",
		  sim_cfg.log_path, strerror(errno));
	  return(EXIT_SIM_ERROR);
	}
    }

  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  signal(SIGPIPE, SIG_IGN);

  if (cpu_init() || eeprom_init(sim_cfg.nvram_path))
    return(EXIT_SIM_ERROR);

  if (eeprom_fresh() && !sim_cfg.reset_switch)
    {
      sim_message("the NVRAM is erased: holding the reset switch at "
		  "power-up to load the factory defaults");
      sim_cfg.reset_switch = 1;
    }

  prom_init(sim_cfg.ethernet, (sim_cfg.faults & FAULT_PROM_CHECKSUM) != 0);
  board_init();
  gatearray_init(!sim_cfg.dec423);
  lance_init();

  if (net_init(sim_cfg.network, sim_cfg.tap_name, sim_cfg.load_path))
    return(EXIT_SIM_ERROR);

  if (sim_cfg.mfg_mode)
    {
      for (port = 0; port < 8; port++)
	if (!port_given[port])
	  sim_cfg.ports[port].kind = LINE_LOOPBACK;


      sim_message("manufacturing mode: loopback connectors on the ports "
		  "not given with --port");
    }
  else if (console_backend)
    {
      port = console_port();

      if (!port_given[port])
	{
	  sim_cfg.ports[port] = console_spec;
	  sim_verbose("console: port %d", port + 1);
	}
    }

  for (port = 0; port < 8; port++)
    if (line_open(port, &sim_cfg.ports[port]))
      return(EXIT_SIM_ERROR);


  if (sim_cfg.trace_path != NULL && cpu_trace_open(sim_cfg.trace_path))
    return(EXIT_SIM_ERROR);

  board_power_up();
  clock_gettime(CLOCK_MONOTONIC, &wall_start);
  next_poll = POLL_CYCLES;
  next_led = LED_CYCLES;
  last_pc = 0;
  halt = 0;

  while (!quit_flag)
    {
      cpu_run_slice(SLICE_CYCLES);
      board_sync();
      now = cpu_now();

      if (now < next_poll)
	continue;

      next_poll = now + POLL_CYCLES;
      line_poll();
      net_poll();

      if (now >= next_led)
	{
	  next_led = now + LED_CYCLES;
	  led_report(0);
	}

      pc = cpu_pc();

      if (pc == last_pc && !halt && halted_at(pc) >= 0)
	{
	  halt = 1;
	  sim_message("the boot ROM halted at %06x: %s", pc,
		      hangs[halted_at(pc)].what);
	  eeprom_report_errlog();

	  if (sim_cfg.exit_on_halt)
	    {
	      exit_status = EXIT_SIM_HALTED;
	      break;
	    }
	}

      last_pc = pc;

      if (sim_cfg.realtime)
	pace(now, &wall_start);

      if (sim_cfg.max_cycles && now >= sim_cfg.max_cycles)
	break;
    }

  line_close_all();

  if (sim_cfg.verbose)
    {
      sim_verbose("stopped after %.3f simulated seconds",
		  (double)cpu_now() / SIM_CPU_HZ);
      eeprom_report_errlog();
      report_selftest();
      led_report(1);
    }

  if (dump_length)
    dump_memory();

  net_close();
  eeprom_close();
  cpu_trace_close();

  if (sim_log != NULL)
    fclose(sim_log);

  return(exit_status);
}


static void
usage(FILE *f)
{
  fprintf(f,
	  "Usage: ds200sim [options]\n"
	  "Simulates a DECserver 200: runs the boot ROM and the system image.\n"
	  "\n"
	  "Hardware:\n"
	  "  --rom-even FILE       the even EPROM (default images/273E5.BIN)\n"
	  "  --rom-odd FILE        the odd EPROM (default images/272E5.BIN)\n"
	  "                        (a default file not in images/ is taken\n"
	  "                        from " DS200_IMAGEDIR ")\n"
	  "  --nvram FILE          keep the NVRAM (EEPROM) in FILE\n"
	  "  --ethernet ADDRESS    the station address, AA-BB-CC-DD-EE-FF\n"
	  "                        (default 08-00-2B-1D-20-01)\n"
	  "  --memory KB           256, 384 or 512 (default 384, or 512\n"
	  "                        with --router)\n"
	  "  --router              strap the board as a DECrouter 200\n"
	  "  --dec423              the DEC423 build (no modem control)\n"
	  "  --mfg-mode            manufacturing mode: the self tests loop;\n"
	  "                        ports without --port get loopback\n"
	  "                        connectors, and there is no console\n"
	  "  --reset-switch        hold the reset switch at power-up\n"
	  "                        (restores the NVRAM factory defaults)\n"
	  "  --no-heartbeat        no transceiver heartbeat (SQE)\n"
	  "  --no-modem-signals    no DSR or DCD on connected ports (other\n"
	  "                        than serial devices)\n"
	  "  --fault NAME          inject a fault: prom-checksum, rom-crc,\n"
	  "                        no-transceiver, no-heartbeat, tick-timer,\n"
	  "                        nvram-checksum (repeatable)\n"
	  "\n"
	  "Connections:\n"
	  "  --network KIND        none (default), mop (the built-in MOP load\n"
	  "                        host), tap:NAME (a Linux TAP interface) or\n"
	  "                        eth:NAME (an Ethernet interface itself, raw;\n"
	  "                        needs root)\n"
	  "  --network-noise N     add N frames a second of other stations'\n"
	  "                        traffic (broadcasts, multicasts, unicasts\n"
	  "                        to other stations), as on a busy LAN\n"
	  "  --load FILE           the image the MOP load host serves\n"
	  "                        (default images/PR0801ENG.SYS)\n"
	  "  --console BACKEND     connect the console port (from the NVRAM,\n"
	  "                        else port 1) to BACKEND (default stdio)\n"
	  "  --port N=BACKEND      connect port N (1-8) to BACKEND\n"
	  "                        BACKEND: stdio, tcp:PORT, pty, loopback\n"
	  "                        (a loopback connector), none, or\n"
	  "                        serial:DEVICE[,local] (a host serial\n"
	  "                        device; local ignores its modem inputs)\n"
	  "\n"
	  "Running:\n"
	  "  --realtime            keep to wall-clock time\n"
	  "  --cycles N            stop after N CPU cycles (10 MHz; N is\n"
	  "                        decimal, or hexadecimal after 0x)\n"
	  "  --seconds S           stop after S simulated seconds\n"
	  "  --keep-running        do not stop when the boot ROM halts\n"
	  "  --leds                report the front panel LEDs\n"
	  "  --trace FILE          write an instruction trace to FILE\n"
	  "  --trace-from N        start the trace at cycle N\n"
	  "  --log FILE            copy the messages, with those of -v, to\n"
	  "                        FILE (replaced at each start)\n"
	  "  --dump ADDR:LENGTH    show memory (hex) when the simulator stops\n"
	  "  -v, --verbose         more messages\n"
	  "  --config FILE         read options from FILE, one per line\n"
	  "  --help                show this help\n"
	  "  --version             show the version\n"
	  "\n"
	  "On a terminal console, CTRL-] then q quits.  Exit status: 0 when\n"
	  "stopped, 1 for a usage error, 2 for a set-up error, 3 when the\n"
	  "boot ROM halts after a self-test failure.\n");
}


/*
** A default image: images/NAME under the current directory, as in the
** project tree, or else the copy that "make install" put in DS200_IMAGEDIR
*/
static char *
default_file(const char *name)
{
  char *path;
  size_t size;


  size = strlen(DS200_IMAGEDIR) + strlen(name) + 16;
  path = malloc(size);

  if (path == NULL)
    {
      fprintf(stderr, "ds200sim: out of memory\n");
      exit(EXIT_SIM_ERROR);
    }

  snprintf(path, size, "images/%s", name);

  if (access(path, R_OK) != 0)
    snprintf(path, size, "%s/%s", DS200_IMAGEDIR, name);

  return(path);
}


/* AA-BB-CC-DD-EE-FF (or with colons) */
static int
parse_ethernet(const char *text, unsigned char *address)
{
  unsigned int b[6];
  int i;


  if (sscanf(text, "%2x-%2x-%2x-%2x-%2x-%2x", &b[0], &b[1], &b[2], &b[3],
	     &b[4], &b[5]) != 6
      && sscanf(text, "%2x:%2x:%2x:%2x:%2x:%2x", &b[0], &b[1], &b[2], &b[3],
		&b[4], &b[5]) != 6)
    return(-1);

  if (b[0] & 1)
    return(-1);

  for (i = 0; i < 6; i++)
    address[i] = (unsigned char)b[i];

  return(0);
}


/* A decimal number, without a sign */
static int
parse_decimal(const char *text, uint64_t *value)
{
  char *end;


  if (!isdigit((unsigned char)text[0]))
    return(-1);

  errno = 0;
  *value = strtoull(text, &end, 10);

  if (errno || *end != '\0')
    return(-1);

  return(0);
}


/* A decimal number, or a hexadecimal one after 0x */
static int
parse_number(const char *text, uint64_t *value)
{
  char *end;


  if (text[0] != '0' || (text[1] != 'x' && text[1] != 'X'))
    return(parse_decimal(text, value));

  if (!isxdigit((unsigned char)text[2]))
    return(-1);

  errno = 0;
  *value = strtoull(text + 2, &end, 16);

  if (errno || *end != '\0')
    return(-1);

  return(0);
}


/* Applies one option; returns nonzero for a bad value */
static int
handle_option(int opt, const char *arg)
{
  struct sim_line_spec spec;
  uint64_t number;
  double seconds;
  char *end;
  long port;
  int i;


  switch (opt)
    {
    case OPT_ROM_EVEN:
      sim_cfg.rom_even = strdup(arg);
      break;

    case OPT_ROM_ODD:
      sim_cfg.rom_odd = strdup(arg);
      break;

    case OPT_NVRAM:
      sim_cfg.nvram_path = strdup(arg);
      break;

    case OPT_ETHERNET:
      if (parse_ethernet(arg, sim_cfg.ethernet))
	{
	  fprintf(stderr, "ds200sim: bad Ethernet address %s\n", arg);
	  return(-1);
	}
      break;

    case OPT_MEMORY:
      if (parse_decimal(arg, &number)
	  || (number != 256 && number != 384 && number != 512))
	{
	  fprintf(stderr, "ds200sim: memory must be 256, 384 or 512\n");
	  return(-1);
	}

      sim_cfg.memory_kb = (int)number;
      memory_given = 1;
      break;

    case OPT_ROUTER:
      sim_cfg.router = 1;
      break;

    case OPT_DEC423:
      sim_cfg.dec423 = 1;
      break;

    case OPT_MFG_MODE:
      sim_cfg.mfg_mode = 1;
      break;

    case OPT_RESET_SWITCH:
      sim_cfg.reset_switch = 1;
      break;

    case OPT_NETWORK:
      if (strcmp(arg, "none") == 0)
	sim_cfg.network = NET_NONE;
      else if (strcmp(arg, "mop") == 0)
	sim_cfg.network = NET_MOP;
      else if (strncmp(arg, "tap:", 4) == 0 && arg[4] != '\0')
	{
	  sim_cfg.network = NET_TAP;
	  sim_cfg.tap_name = strdup(arg + 4);
	}
      else if (strncmp(arg, "eth:", 4) == 0 && arg[4] != '\0')
	{
	  sim_cfg.network = NET_ETH;
	  sim_cfg.tap_name = strdup(arg + 4);
	}
      else
	{
	  fprintf(stderr, "ds200sim: bad network %s\n", arg);
	  return(-1);
	}
      break;

    case OPT_LOAD:
      sim_cfg.load_path = strdup(arg);
      break;

    case OPT_NOISE:
      if (parse_decimal(arg, &number) || number > 10000)
	{
	  fprintf(stderr, "ds200sim: bad network noise rate %s (0-10000)\n",
		  arg);
	  return(-1);
	}

      sim_cfg.noise = (int)number;
      break;

    case OPT_CONSOLE:
      if (line_parse(arg, &console_spec))
	{
	  fprintf(stderr, "ds200sim: bad console backend %s\n", arg);
	  return(-1);
	}

      console_backend = console_spec.kind != LINE_NONE;
      break;

    case OPT_PORT:
      port = strtol(arg, &end, 10);

      if (port < 1 || port > 8 || *end != '=' || line_parse(end + 1, &spec))
	{
	  fprintf(stderr, "ds200sim: bad port %s (N=BACKEND)\n", arg);
	  return(-1);
	}

      sim_cfg.ports[port - 1] = spec;
      port_given[port - 1] = 1;
      break;

    case OPT_NO_HEARTBEAT:
      sim_cfg.heartbeat = 0;
      break;

    case OPT_NO_MODEM:
      sim_cfg.modem_signals = 0;
      break;

    case OPT_FAULT:
      for (i = 0; faults[i].name != NULL; i++)
	if (strcmp(faults[i].name, arg) == 0)
	  break;


      if (faults[i].name == NULL)
	{
	  fprintf(stderr, "ds200sim: unknown fault %s\n", arg);
	  return(-1);
	}

      sim_cfg.faults |= faults[i].bit;
      break;

    case OPT_LEDS:
      sim_cfg.leds = 1;
      break;

    case OPT_REALTIME:
      sim_cfg.realtime = 1;
      break;

    case OPT_TRACE:
      sim_cfg.trace_path = strdup(arg);
      break;

    case OPT_TRACE_FROM:
      if (parse_number(arg, &sim_cfg.trace_from))
	{
	  fprintf(stderr, "ds200sim: bad cycle number %s\n", arg);
	  return(-1);
	}
      break;

    case OPT_LOG:
      sim_cfg.log_path = strdup(arg);
      break;

    case 'v':
      sim_cfg.verbose = 1;
      break;

    case OPT_CYCLES:
      if (parse_number(arg, &number))
	{
	  fprintf(stderr, "ds200sim: bad cycle count %s\n", arg);
	  return(-1);
	}

      sim_cfg.max_cycles = number;
      break;

    case OPT_SECONDS:
      seconds = strtod(arg, &end);

      if (end == arg || *end != '\0' || !isfinite(seconds) || seconds <= 0
	  || seconds > 1e9)
	{
	  fprintf(stderr, "ds200sim: bad number of seconds %s\n", arg);
	  return(-1);
	}

      sim_cfg.max_cycles = seconds * SIM_CPU_HZ;
      break;

    case OPT_KEEP_RUNNING:
      sim_cfg.exit_on_halt = 0;
      break;

    case OPT_DUMP:
      end = (char *)arg;

      if (isxdigit((unsigned char)arg[0]))
	dump_addr = (uint32_t)strtoul(arg, &end, 16);

      if (end != arg && *end == ':' && isxdigit((unsigned char)end[1]))
	dump_length = (uint32_t)strtoul(end + 1, &end, 16);
      else
	end = (char *)arg;

      if (end == arg || *end != '\0')
	{
	  fprintf(stderr, "ds200sim: bad dump range %s (ADDR:LENGTH, in "
		  "hexadecimal)\n", arg);
	  return(-1);
	}
      break;

    case OPT_CONFIG:
      break;

    case OPT_HELP:
      usage(stdout);
      exit(EXIT_SIM_OK);
      break;

    case OPT_VERSION:
      printf("ds200sim %s\n", DS200_VERSION);
      exit(EXIT_SIM_OK);
      break;

    default:
      return(-1);
    }

  return(0);
}


static int
parse_args(int argc, char **argv)
{
  int opt;


  optind = 1;

  while (1)
    {
      opt = getopt_long(argc, argv, "v", long_options, NULL);

      if (opt == -1)
	break;

      if (opt == '?')
	{
	  usage(stderr);
	  return(-1);
	}

      if (handle_option(opt, optarg))
	return(-1);
    }

  if (optind < argc)
    {
      fprintf(stderr, "ds200sim: unexpected argument %s\n", argv[optind]);
      return(-1);
    }

  return(0);
}


/* A configuration file: long options without the dashes, one per line */
static int
read_config(const char *path)
{
  char line[1024], *name, *value, *end;
  FILE *f;
  int i, number;


  f = fopen(path, "r");

  if (f == NULL)
    {
      fprintf(stderr, "ds200sim: cannot open %s: %s\n", path,
	      strerror(errno));
      return(-1);
    }

  number = 0;

  while (fgets(line, sizeof(line), f) != NULL)
    {
      number++;
      name = line + strspn(line, " \t");
      end = name + strcspn(name, "#\r\n");
      *end = '\0';

      while (end > name && (end[-1] == ' ' || end[-1] == '\t'))
	*--end = '\0';

      if (*name == '\0')
	continue;

      if (strncmp(name, "--", 2) == 0)
	name += 2;

      value = name + strcspn(name, " \t=");

      if (*value != '\0')
	{
	  *value++ = '\0';
	  value += strspn(value, " \t=");
	}

      for (i = 0; long_options[i].name != NULL; i++)
	if (strcmp(long_options[i].name, name) == 0)
	  break;


      if (long_options[i].name == NULL
	  || (long_options[i].has_arg == required_argument && *value == '\0')
	  || handle_option(long_options[i].val, value))
	{
	  fprintf(stderr, "ds200sim: %s:%d: bad option %s\n", path, number,
		  name);
	  fclose(f);
	  return(-1);
	}
    }

  fclose(f);

  return(0);
}


static void
on_signal(int sig)
{
  quit_flag = 1;
  exit_status = EXIT_SIM_OK;
  (void)sig;
}


/* The index of the hang loop at pc, or -1 */
static int
halted_at(uint32_t pc)
{
  int i;


  for (i = 0; hangs[i].what != NULL; i++)
    if (hangs[i].pc == pc)
      return(i);



  return(-1);
}


/* Keeps simulated time from running ahead of the wall clock */
static void
pace(uint64_t now, struct timespec *start)
{
  struct timespec wall, delay;
  double sim_seconds, wall_seconds, ahead;


  clock_gettime(CLOCK_MONOTONIC, &wall);
  sim_seconds = (double)now / SIM_CPU_HZ;
  wall_seconds = (double)(wall.tv_sec - start->tv_sec)
    + (double)(wall.tv_nsec - start->tv_nsec) / 1e9;
  ahead = sim_seconds - wall_seconds;

  if (ahead > 0.002)
    {
      delay.tv_sec = ahead;
      delay.tv_nsec = (ahead - delay.tv_sec) * 1e9;
      nanosleep(&delay, NULL);
    }
}


/* The console port (0-7): NVRAM server parameter byte 0x58, else port 1 */
static int
console_port(void)
{
  unsigned int port;


  port = eeprom_read(0x58);

  if (port >= 1 && port <= 8)
    return((int)port - 1);
  return(0);
}


/*
** The self-test results the boot ROM leaves in its parameter block (whose
** address it keeps at 0x558): the status bits (d6) at +0x4a and the NVRAM
** bad-block mask at +0x4e.
*/
static void
report_selftest(void)
{
  uint32_t block;


  block = cpu_peek_32(0x558);

  if (block != 0x3ff00 && block != 0x5ff00 && block != 0x7ff00)
    return;

  sim_message("self-test status %08x, NVRAM status %08x (parameter block "
	      "%06x)", cpu_peek_32(block + 0x4a), cpu_peek_32(block + 0x4e),
	      block);
}


/* The --dump option: memory in hexadecimal, 16 bytes a line */
static void
dump_memory(void)
{
  uint32_t addr, word;
  int i;


  for (addr = dump_addr & ~15u; addr < dump_addr + dump_length; addr += 16)
    {
      printf("%06x:", addr);

      for (i = 0; i < 16; i += 4)
	{
	  word = cpu_peek_32(addr + (uint32_t)i);
	  printf(" %08x", word);
	}

      printf("\n");
    }
}


void
sim_message(const char *format, ...)
{
  va_list ap;


  fputs("ds200sim: ", stderr);
  va_start(ap, format);
  vfprintf(stderr, format, ap);
  va_end(ap);
  fputc('\n', stderr);

  if (sim_log != NULL)
    {
      va_start(ap, format);
      vfprintf(sim_log, format, ap);
      va_end(ap);
      fputc('\n', sim_log);
      fflush(sim_log);
    }
}


void
sim_verbose(const char *format, ...)
{
  char text[1024];
  va_list ap;


  if (!sim_cfg.verbose && sim_log == NULL)
    return;

  va_start(ap, format);
  vsnprintf(text, sizeof(text), format, ap);
  va_end(ap);

  if (sim_cfg.verbose)
    fprintf(stderr, "ds200sim: %s\n", text);

  if (sim_log != NULL)
    {
      fprintf(sim_log, "%s\n", text);
      fflush(sim_log);
    }
}


void
sim_quit(int status)
{
  exit_status = status;
  quit_flag = 1;
}
