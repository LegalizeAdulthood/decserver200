/*
**
**  console.c - polled serial ports and console output for the DECserver 200
**
** Copyright (c) 2026 Large Scale Systems Museum
** By Dave McGuire <mcguire@lssmuseum.org>
**
** The ports are driven without interrupts.  The boot ROM leaves the
** console port (port 1 unless NVRAM says otherwise) set up at its NVRAM
** speed, 9600 baud by default; ds200_port_init() sets a port up anew.
** ds200_printf() understands %c %s %d %u %x %X and %%, with an optional
** "-" flag (left-justify a string), "0" flag, field width and "l" size.
**
*/

#include <stdarg.h>
#include "ds200/ds200.h"

void ds200_port_init(int, int, unsigned char, unsigned char);
int ds200_port_ready(int);
int ds200_port_getc(int);
void ds200_port_putc(int, int);
void ds200_putc(int);
void ds200_puts(const char *);
int ds200_getc(void);
int ds200_kbhit(void);
void ds200_printf(const char *, ...);
static void put_string(const char *, int, int);
static void put_number(unsigned long, unsigned int, int, int, int);

int ds200_console_port = 1;


/*
** Sets up port (1-8) at a speed (DUART_BAUD_*) with the given mode
** register values, for example DUART_MR1_BITS8 | DUART_MR1_PARITY_NONE
** and DUART_MR2_STOP1, with the receiver and transmitter enabled.
*/
void
ds200_port_init(int port, int speed, unsigned char mr1, unsigned char mr2)
{
  DS200_PORT_CR(port) = DUART_CR_RESET_RX;
  DS200_PORT_CR(port) = DUART_CR_RESET_TX;
  DS200_PORT_CR(port) = DUART_CR_RESET_ERROR;
  DS200_PORT_CR(port) = DUART_CR_RESET_MR;
  DS200_PORT_MR(port) = mr1;
  DS200_PORT_MR(port) = mr2;
  DS200_PORT_CSR(port) = DUART_CSR(speed);
  DS200_PORT_CR(port) = DUART_CR_RX_ENABLE | DUART_CR_TX_ENABLE;
}


int
ds200_port_ready(int port)
{
  return((DS200_PORT_SR(port) & DUART_SR_RXRDY) != 0);
}


int
ds200_port_getc(int port)
{
  while (!ds200_port_ready(port))
    ;
  return(DS200_PORT_DATA(port));
}


void
ds200_port_putc(int port, int c)
{
  while ((DS200_PORT_SR(port) & DUART_SR_TXRDY) == 0)
    ;

  DS200_PORT_DATA(port) = (unsigned char)c;
}


void
ds200_putc(int c)
{
  ds200_port_putc(ds200_console_port, c);
}


void
ds200_puts(const char *s)
{
  while (*s)
    ds200_putc(*s++);
}


int
ds200_getc(void)
{
  return(ds200_port_getc(ds200_console_port));
}


int
ds200_kbhit(void)
{
  return(ds200_port_ready(ds200_console_port));
}


void
ds200_printf(const char *format, ...)
{
  va_list ap;
  const char *s;
  int width, zero, is_long, left;
  unsigned long value;
  long svalue;


  va_start(ap, format);

  while (*format)
    {
      if (*format != '%')
	{
	  ds200_putc(*format++);
	  continue;
	}

      format++;
      zero = 0;
      width = 0;
      is_long = 0;
      left = 0;

      if (*format == '-')
	{
	  left = 1;
	  format++;
	}

      if (*format == '0')
	{
	  zero = 1;
	  format++;
	}

      while (*format >= '0' && *format <= '9')
	width = width * 10 + *format++ - '0';

      if (*format == 'l')
	{
	  is_long = 1;
	  format++;
	}

      switch (*format)
	{
	case 'c':
	  ds200_putc(va_arg(ap, int));
	  break;

	case 's':
	  s = va_arg(ap, const char *);
	  put_string(s ? s : "(null)", width, left);
	  break;

	case 'd':
	  if (is_long)
	    svalue = va_arg(ap, long);
	  else
	    svalue = va_arg(ap, int);

	  if (svalue < 0)
	    {
	      ds200_putc('-');
	      put_number((unsigned long)-svalue, 10, width, zero, 0);
	    }
	  else
	    put_number((unsigned long)svalue, 10, width, zero, 0);
	  break;

	case 'u':
	case 'x':
	case 'X':
	  if (is_long)
	    value = va_arg(ap, unsigned long);
	  else
	    value = va_arg(ap, unsigned int);

	  put_number(value, *format == 'u' ? 10 : 16, width, zero,
		     *format == 'X');
	  break;

	case '%':
	  ds200_putc('%');
	  break;

	case '\0':
	  format--;
	  break;

	default:
	  ds200_putc('%');
	  ds200_putc(*format);
	  break;
	}

      format++;
    }

  va_end(ap);
}


/* A string, padded with spaces to width on the left or the right */
static void
put_string(const char *s, int width, int left)
{
  int n;


  n = 0;

  while (s[n])
    n++;

  if (!left)
    while (width-- > n)
      ds200_putc(' ');

  ds200_puts(s);

  if (left)
    while (width-- > n)
      ds200_putc(' ');
}


static void
put_number(unsigned long value, unsigned int base, int width, int zero,
	   int upper)
{
  char digits[12];
  const char *set;
  int n;


  set = upper ? "0123456789ABCDEF" : "0123456789abcdef";
  n = 0;

  while (value != 0 || n == 0)
    {
      digits[n++] = set[value % base];
      value /= base;
    }

  while (width > n)
    {
      ds200_putc(zero ? '0' : ' ');
      width--;
    }

  while (n > 0)
    ds200_putc(digits[--n]);
}
