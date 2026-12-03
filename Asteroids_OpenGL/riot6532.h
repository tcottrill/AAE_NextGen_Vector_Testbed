// -----------------------------------------------------------------------------
// MOS/Synertek 6532 RIOT (RAM-I/O-Timer)
//
// Ported from AAE's machine/riot6532 (itself from the M.A.M.E.(TM) 0.159
// riot6532_device): register decode, port I/O, PA7 edge-detect IRQ and the
// timer's count-down / underflow-latch / free-run-at-/1 behaviour follow that
// reference exactly. Portions remain copyright the original MAME authors and
// contributors; GNU GPL v3 or later, as the rest of this project.
//
// What differs from AAE: the timer is not an AAE timer_alloc() slot. This
// project's timers restart at every frame and cannot count a /1024 RIOT period,
// so the chip keeps its expiry as an absolute cycle count of the CPU that clocks
// it (cpu_get_eterna_ticks) and poll() - called after every instruction of that
// CPU by the driver - takes the expiry and raises the IRQ at the right cycle.
//
// IRQ callback: the 6809 core's irq_line() is a latch that the core lowers when
// it takes the interrupt, so update_irqstate() re-invokes the callback with
// state=1 on every evaluation where the condition holds (not only on the
// low-to-high edge); the high-to-low edge is reported once, as in MAME.
// -----------------------------------------------------------------------------
#pragma once

#include "types.h"

class riot6532_device
{
public:
	riot6532_device() = default;

	// `cpu` is the CPU index whose cycle count clocks the chip (one tick per CPU
	// cycle, so `clock` is only kept for reference). Calls reset().
	void init(int cpu, UINT32 clock);

	// Power-on / machine-reset state (MAME device_reset): registers, DDRs and IRQ
	// enables clear and the timer counts down from 0xFF at /1024.
	void reset();

	// CPU side. `offset` is the low 5 address bits (A4-A0).
	UINT8 reg_r(UINT8 offset);
	void  reg_w(UINT8 offset, UINT8 data);

	// Take any timer expiry that has happened. Call after every instruction of the
	// chip's CPU.
	void poll();

	// Peripheral side: push pin levels of port A / B.
	void porta_in_set(UINT8 data, UINT8 mask);
	void portb_in_set(UINT8 data, UINT8 mask);

	UINT8 porta_in_get()  const { return m_port[0].m_in; }
	UINT8 portb_in_get()  const { return m_port[1].m_in; }
	UINT8 porta_out_get() const { return m_port[0].m_out; }
	UINT8 portb_out_get() const { return m_port[1].m_out; }

	// Wiring; every callback is optional.
	void set_in_pa_cb(UINT8(*cb)())      { m_in_pa_cb = cb; }
	void set_out_pa_cb(void (*cb)(UINT8)) { m_out_pa_cb = cb; }
	void set_in_pb_cb(UINT8(*cb)())      { m_in_pb_cb = cb; }
	void set_out_pb_cb(void (*cb)(UINT8)) { m_out_pb_cb = cb; }
	void set_irq_cb(void (*cb)(int))     { m_irq_cb = cb; }

private:
	riot6532_device(const riot6532_device&) = delete;
	riot6532_device& operator=(const riot6532_device&) = delete;

	struct riot_port
	{
		UINT8 m_in = 0;
		UINT8 m_out = 0;
		UINT8 m_ddr = 0;
	};

	enum { TIMER_IDLE, TIMER_COUNTING, TIMER_FINISHING };

	void  update_irqstate();
	void  update_pa7_state();
	static UINT8 apply_ddr(const riot_port& p) { return (UINT8)((p.m_out & p.m_ddr) | (p.m_in & ~p.m_ddr)); }
	UINT8  get_timer() const;
	UINT32 ticks_remaining() const;
	long long now() const;
	void  arm(UINT32 ticks);   // timer expires `ticks` cycles from now
	void  timer_end();

	riot_port m_port[2];

	UINT8(*m_in_pa_cb)() = nullptr;
	void  (*m_out_pa_cb)(UINT8) = nullptr;
	UINT8(*m_in_pb_cb)() = nullptr;
	void  (*m_out_pb_cb)(UINT8) = nullptr;
	void  (*m_irq_cb)(int) = nullptr;

	UINT8 m_irqstate = 0;
	UINT8 m_irqenable = 0;
	int   m_irq = 0;

	UINT8 m_pa7dir = 0;    // 0x80 = high-to-low, 0x00 = low-to-high
	UINT8 m_pa7prev = 0;

	UINT8 m_timershift = 10;
	int   m_timerstate = TIMER_IDLE;

	int       m_cpu = 0;
	UINT32    m_clock = 0;
	bool      m_armed = false;
	long long m_expire = 0;   // absolute CPU cycle the timer runs out
};
