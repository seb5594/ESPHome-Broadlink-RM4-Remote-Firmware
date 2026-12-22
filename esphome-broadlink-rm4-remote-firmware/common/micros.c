/*
 * A clock that never steps back on the Realtek RTL8720C.
 *
 * LibreTiny calculates micros() from the FreeRTOS tick count and the position
 * of the tick timer. The tick interrupt has the lowest priority of all. When a
 * millisecond ends while another interrupt is being served, the timer has
 * already started over, but the tick is not counted yet: micros() is 1000 us
 * behind until that interrupt is done.
 *
 * ESPHome's remote_receiver times every edge inside the interrupt of its pin.
 * A single step back makes it lose the end of the code. It then hands out its
 * whole buffer again and again, which logs "Buffer overflow" and floods Home
 * Assistant with codes that nobody sent. The RF receiver only gets a damaged
 * pulse out of it.
 *
 * The firmware is linked with -Wl,--wrap=micros (see the `esphome:` block in
 * rtl8720c.yaml), so every call ends up in the function below. It reads the
 * free-running microsecond timer that the chip starts at boot, which does not
 * depend on any interrupt.
 *
 * ESPHome 2026.12 brings the same fix. The function is weak, so ESPHome's own
 * version takes over there without a conflict.
 */

#include <hal_timer.h>

#if !LT_RTL8720C
#error "micros.c is only meant for the Realtek RTL8720C"
#endif

/* Called from interrupt handlers, so it is placed in RAM like those. */
__attribute__((weak, noinline, section(".sram.text"))) unsigned long __wrap_micros(void) {
	return hal_read_curtime_us();
}
