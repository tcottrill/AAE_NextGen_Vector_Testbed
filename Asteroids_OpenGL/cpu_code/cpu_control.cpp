#include "cpu_control.h"
#include "sys_log.h"
#include "aae_mame_driver.h"
#include "timer.h"

extern void video_update(int dummy);
extern void asteroidint(int dummy);
extern void asteroidint2(int dummy);
extern void asteroidint3(int dummy);
////Interrupt Variables
static int cpu_type;
static int active_cpu, totalcpu;
static int cyclecount[MAX_CPU];
static int interrupt_count[MAX_CPU];
static int interrupt_pending[MAX_CPU];

static int framecnt = 0;
static int intcnt = 0;
static int reset_cpu_status[MAX_CPU];
static int interrupt_enable[MAX_CPU];
static int cpu_enabled[MAX_CPU];
static int interrupt_vector[MAX_CPU];

// NEW CPU VARS
static int tickcount[MAX_CPU];
static long long eterna_ticks[MAX_CPU];   // cycles since power-on, per CPU
static int totalcycles[MAX_CPU];
static int ran_this_frame[MAX_CPU];
static int current_slice;
static int running;	/* number of cycles that the CPU emulation was requested to run */
/* (needed by cpu_getfcount) */
static int next_interrupt;	/* cycle count (relative to start of frame) when next interrupt will happen */
static int iloops[MAX_CPU];
static int watchdog_timer = 0;
static int watchdog_counter = 0;

cpu_z80* m_cpu_z80[MAX_CPU];
cpu_6502* m_cpu_6502[MAX_CPU];
cpu_m6809* m_cpu_6809[MAX_CPU];

// cpu_yield() support: set (per CPU) when a memory handler asks the running CPU to end its
// timeslice early; cpu_run_all() checks and clears it after each cpu_exec().
static bool s_cpu_yield_pending[MAX_CPU];
// Optional per-CPU callbacks run at the end of cpu_reset() (machine-reset hooks).
static void (*s_reset_callback[MAX_CPU])();

// 64K CPU address spaces (allocated/freed by this driver).
unsigned char* GI[MAX_CPU] = { nullptr, nullptr, nullptr, nullptr };

void init6502(struct MemoryReadByte* read, struct MemoryWriteByte* write, int mem_top, int cpunum)
{
	active_cpu = cpunum;
	m_cpu_6502[cpunum] = new cpu_6502(GI[cpunum], read, write, mem_top, cpunum);

	//m_cpu_6502[cpunum]->enableDirectStackPage(true);
	//m_cpu_6502[cpunum]->enableDirectZeroPage(true);

	m_cpu_6502[cpunum]->reset6502();
	LOG_INFO("Finished Configuring CPU");
}

void init_z80(struct MemoryReadByte* read, struct MemoryWriteByte* write, struct z80PortRead* portread, struct z80PortWrite* portwrite, int cpunum)
{
	active_cpu = cpunum;
	m_cpu_z80[cpunum] = new cpu_z80(GI[cpunum],
		read,
		write,
		portread,
		portwrite,
		0xffff,
		cpunum);
	m_cpu_z80[cpunum]->mz80reset();
	LOG_INFO("Z80 Init Completed for CPU %d", cpunum);
}

void init6809(struct MemoryReadByte* read, struct MemoryWriteByte* write, int cpunum)
{
	active_cpu = cpunum;
	delete m_cpu_6809[cpunum];
	m_cpu_6809[cpunum] = new cpu_m6809(GI[cpunum], read, write, cpunum);
	m_cpu_6809[cpunum]->reset6809();
	LOG_INFO("6809 Init Completed for CPU %d", cpunum);
}

void cpu_set_reset_callback(int cpunum, void (*callback)())
{
	if (cpunum >= 0 && cpunum < MAX_CPU) s_reset_callback[cpunum] = callback;
}

static int get_exact_cyclecount(int cpu)
{
	int pending = 0;

	switch (Machine->gamedrv->cpu[cpu].cpu_type)
	{
	case CPU_M6502: pending = m_cpu_6502[cpu]->get6502ticks(0);         break;
	case CPU_MZ80:  pending = m_cpu_z80[cpu]->mz80GetElapsedTicks(0);   break;
	case CPU_6809:  pending = m_cpu_6809[cpu]->get6809ticks(0);         break;

	default:        pending = 0; break;
	}
	return tickcount[cpu] + pending;
}

int cpu_scale_by_cycles(int val)
{
	const int cpu = active_cpu;
	const int sclock = Machine->gamedrv->cpu[cpu].cpu_freq;
	const int max = (sclock > 0 && Machine->gamedrv->fps > 0)
		? (sclock / Machine->gamedrv->fps) : 1;
	const int cur = get_exact_cyclecount(cpu);
	double t = (max > 0) ? (double)cur / (double)max : 0.0;
	if (t > 1.0) t = 0.99;
	//LOG_INFO("cpu scale by cycles returning %d", (int)(val * t));
	return (int)(val * t);
}

int get_current_cpu()
{
	return active_cpu;
}

void interrupt_enable_w(UINT32 address, UINT8 data, struct MemoryWriteByte* pMemWrite)
{
	int cpunum = (active_cpu < 0) ? 0 : active_cpu;
	interrupt_enable[cpunum] = data & 1;

	/* make sure there are no queued interrupts */
	if (data == 0) cpu_clear_pending_interrupts(cpunum);
}

void interrupt_vector_w(UINT16 address, UINT8 data, struct z80PortWrite* pPW)
{
	int cpunum = (active_cpu < 0) ? 0 : active_cpu;
	if (interrupt_vector[cpunum] != data)
	{
		//LOG_INFO("CPU#%d interrupt_vector_w $%02x\n", cpunum, data);
		interrupt_vector[cpunum] = data;

		/* make sure there are no queued interrupts */
		cpu_clear_pending_interrupts(cpunum);
	}
}

void cpu_disable_interrupts(int cpunum, int val)
{
	interrupt_enable[cpunum] = val;
}

void cpu_clear_pending_interrupts(int cpunum)
{
	interrupt_pending[cpunum] = 0;
}

void set_interrupt_vector(int data)
{
	int cpunum = get_current_cpu();
	if (interrupt_vector[cpunum] != data)
	{
		interrupt_vector[cpunum] = data;

		// make sure there are no queued interrupts
		cpu_clear_pending_interrupts(cpunum);
	}
}

int cpu_getcycles_internal()
{
	//int cycles = 0;
//	switch (cpu_type)
	//{
	//case CPU_MZ80: cycles = m_cpu_z80[get_current_cpu()]->mz80GetElapsedTicks(0xff); break;
	//}
	//return cycles;
	return cyclecount[active_cpu];
}

int cpu_getcycles(int reset) //Only returns cycles from current context cpu
{
	return cyclecount[active_cpu];
}

void cpu_clear_cyclecount(int cpunum)
{
	cyclecount[cpunum] = 0;
}

void cpu_clear_cyclecount_eof()
{
	int x;

	for (x = 0; x < totalcpu; x++)
	{
		//LOG_INFO("Cycles this frame for CPU%d: %d", x, cyclecount[x]);
		cyclecount[x] = 0;
		if (m_cpu_z80[x]) m_cpu_z80[x]->mz80GetElapsedTicks(0xff);
	}
}

void cpu_setcontext(int cpunum)
{
}

void cpu_getcontext(int cpunum)
{
}

void cpu_do_int_imm(int cpunum, int int_type)
{
	// Respect per-CPU interrupt enable
	if (!interrupt_enable[cpunum]) return;

	switch (cpu_type)
	{
	case CPU_MZ80:
		if (int_type == INT_TYPE_NMI) m_cpu_z80[cpunum]->mz80nmi();
		else                          m_cpu_z80[cpunum]->mz80int(interrupt_vector[cpunum]);
		break;

	case CPU_M6502:
		if (int_type == INT_TYPE_NMI) m_cpu_6502[cpunum]->nmi6502();
		else                          m_cpu_6502[cpunum]->irq6502();
		break;

	case CPU_6809:
		m_cpu_6809[cpunum]->m6809_Cause_Interrupt((int_type == INT_TYPE_NMI) ? M6809_INT_NMI : M6809_INT_IRQ);
		break;

	default:
		// Unknown/unsupported CPU type: do nothing
		break;
	}
}

void cpu_do_nmi()
{
	switch (cpu_type)
	{
	case CPU_M6502:	m_cpu_6502[get_current_cpu()]->nmi6502(); break;
	case CPU_MZ80:m_cpu_z80[get_current_cpu()]->mz80nmi(); break;
	}
	LOG_INFO("nmi called on cpu %d at cycles %d", get_current_cpu(), cyclecount[get_current_cpu()]);
}

void cpu_do_int()
{
	switch (cpu_type)
	{
	case CPU_M6502:	m_cpu_6502[get_current_cpu()]->irq6502(); break;
	case CPU_MZ80: m_cpu_z80[get_current_cpu()]->mz80int(0xff); break;
	}
	LOG_INFO("int called on cpu %d at cycles %d", get_current_cpu(), cyclecount[get_current_cpu()]);
}

void cpu_do_interrupt(int int_type)
{
	switch (int_type)
	{
	case INT_TYPE_INT: cpu_do_int(); break;
	case INT_TYPE_NMI: cpu_do_nmi(); break;
	}
}

void cpu_set_interrupt(int cpunum, int int_type)
{
	interrupt_pending[cpunum] = int_type;
}

int cpu_exec(int cpu, int cycles)
{
	int ticks = 0;
	//LOG_INFO("Calling CPU Exec");
	//Run cycles depending on which cpu
	switch (Machine->gamedrv->cpu[cpu].cpu_type)
	{
	case CPU_MZ80:
		m_cpu_z80[cpu]->mz80exec(cycles);
		ticks = m_cpu_z80[cpu]->mz80GetElapsedTicks(0xff);
		break;

	case CPU_M6502:
		m_cpu_6502[cpu]->exec6502(cycles);
		ticks = m_cpu_6502[active_cpu]->get6502ticks(0xff);
		break;

	case CPU_6809:
		m_cpu_6809[cpu]->exec6809(cycles);
		ticks = m_cpu_6809[cpu]->get6809ticks(0xff);
		break;
	}
	// Update the cyclecount and the interrupt timers.
	cyclecount[cpu] += ticks;
	eterna_ticks[cpu] += ticks;
	//timer_update(ticks, active_cpu);
	return ticks;
}

void cpu_run_all(void)
{
	int ran, target_cycles, next_interrupt_cycles;

	// reset per-frame accumulators
	tickcount[0] = tickcount[1] = tickcount[2] = tickcount[3] = 0;
	totalcycles[0] = totalcycles[1] = totalcycles[2] = totalcycles[3] = 0;
	ran_this_frame[0] = ran_this_frame[1] = ran_this_frame[2] = ran_this_frame[3] = 0;

	active_cpu = 0;
	//Reset timers
	timer_clear_all_eof();
	// Per-CPU frame timing (32-bit)
	int cycles_per_frame[4] = { 0,0,0,0 };
	int divisions[4] = { 0,0,0,0 };
	int intpasses[4] = { 0,0,0,0 };

	// Initialize per-CPU loop counts and timing
	for (active_cpu = 0; active_cpu < totalcpu; active_cpu++)
	{
		if (reset_cpu_status[active_cpu]) {
			cpu_reset(active_cpu);
		}

		const int freq = Machine->gamedrv->cpu[active_cpu].cpu_freq;
		const int fps = Machine->gamedrv->fps;
		cycles_per_frame[active_cpu] = (fps > 0) ? (freq / fps) : 0;

		divisions[active_cpu] = Machine->gamedrv->cpu[active_cpu].cpu_divisions;
		intpasses[active_cpu] = Machine->gamedrv->cpu[active_cpu].cpu_intpass_per_frame;

		if (cpu_enabled[active_cpu]) {
			iloops[active_cpu] = (intpasses[active_cpu] > 0) ? (intpasses[active_cpu] - 1) : -1;
		}
		else {
			iloops[active_cpu] = -1;
		}
	}

	// Use the maximum divisions across all CPUs as the global slice count
	int max_divisions = 1;
	for (int i = 0; i < totalcpu; i++) {
		if (Machine->gamedrv->cpu[i].cpu_type != CPU_NONE) {
			if (divisions[i] > max_divisions) max_divisions = divisions[i];
		}
	}

	// Track, per CPU, which per-CPU slice index we've already advanced to
	int last_idx_for_cpu[4] = { 0,0,0,0 };

	// Global slice loop: 0 .. max_divisions-1 (stable bound)
	for (current_slice = 0; current_slice < max_divisions; current_slice++)
	{
		// Iterate CPUs each global slice
		for (active_cpu = 0; active_cpu < totalcpu; active_cpu++)
		{
			if (!cpu_enabled[active_cpu]) continue;
			if (Machine->gamedrv->cpu[active_cpu].cpu_type == CPU_NONE) continue;

			const int divs = divisions[active_cpu];
			if (divs <= 0) continue; // nothing scheduled for this CPU

			// Map global slice to this CPU's per-CPU slice index in [1..divs]
			// We only run when this mapped index advances beyond what we've already done.
			const int next_idx_for_cpu = (int)(((current_slice + 1) * divs) / max_divisions);
			if (next_idx_for_cpu <= last_idx_for_cpu[active_cpu]) continue;

			// Target cycles for THIS CPU at end of its next per-CPU slice
			target_cycles = (divs > 0) ? ((cycles_per_frame[active_cpu] * next_idx_for_cpu) / divs) : 0;

			if (totalcpu > 1) { cpu_setcontext(active_cpu); }

			// Compute the next interrupt boundary (in cycles since frame start) for THIS CPU
			// Only meaningful if we have interrupt passes this frame
			if (iloops[active_cpu] >= 0 && intpasses[active_cpu] > 0) {
				next_interrupt_cycles =
					(cycles_per_frame[active_cpu] * (intpasses[active_cpu] - iloops[active_cpu])) / intpasses[active_cpu];
			}
			else {
				// No interrupt expected; push boundary past our target so it won’t trigger
				next_interrupt_cycles = target_cycles;
			}

			// Run until we reach the per-CPU slice target, respecting the next interrupt boundary
			while (ran_this_frame[active_cpu] < target_cycles)
			{
				int running;
				if (ran_this_frame[active_cpu] < next_interrupt_cycles && next_interrupt_cycles < target_cycles)
					running = next_interrupt_cycles - ran_this_frame[active_cpu];
				else
					running = target_cycles - ran_this_frame[active_cpu];

				// Safety: avoid zero/negative runs
				if (running <= 0) break;

				s_cpu_yield_pending[active_cpu] = false;   // only a yield raised during THIS run counts
				ran = cpu_exec(active_cpu, running);

				// Scheduler-owned accounting
				tickcount[active_cpu] += ran;
				ran_this_frame[active_cpu] += ran;
				totalcycles[active_cpu] += ran;

				// Handle interrupt pass boundary
				if (iloops[active_cpu] >= 0 && intpasses[active_cpu] > 0 &&
					ran_this_frame[active_cpu] >= next_interrupt_cycles)
				{
					if (Machine->gamedrv->cpu[active_cpu].int_cpu) {
						Machine->gamedrv->cpu[active_cpu].int_cpu(1);
					}

					iloops[active_cpu]--;

					// Recompute next interrupt boundary for this CPU (if more left this frame)
					if (iloops[active_cpu] >= 0) {
						next_interrupt_cycles =
							(cycles_per_frame[active_cpu] * (intpasses[active_cpu] - iloops[active_cpu])) / intpasses[active_cpu];
					}
					else {
						next_interrupt_cycles = target_cycles;
					}
				}

				// MAME-style synchronize(): a latch write during this run (cpu_yield()) ended the
				// timeslice early. Leave the slice so the other CPU runs now; this CPU picks up the
				// shortfall in the next slice (its target is a running per-frame total). Not on the
				// frame's last slice: nothing is left to catch up in.
				if (s_cpu_yield_pending[active_cpu])
				{
					s_cpu_yield_pending[active_cpu] = false;
					if (current_slice != max_divisions - 1) break;
				}
			}

			if (totalcpu > 1) { cpu_getcontext(active_cpu); }

			// We have advanced this CPU to its mapped per-CPU slice index
			last_idx_for_cpu[active_cpu] = next_idx_for_cpu;
		} // for each CPU
	} // for each global slice

	// End of CPU Update, update and check frame counter
	//cpu_framecounter++;
	//if (cpu_framecounter > 0xffff) { cpu_framecounter = 0; }
}

void cpu_reset(int cpunum)
{
	LOG_INFO("CPU RESET CALLED ON cpu %d !!----------", cpunum);

	// The core fetches its reset vector through the memory handlers, which index GI[active_cpu]:
	// run the reset in the context of the CPU being reset (a main CPU can reset the sound CPU
	// from a write handler), then put the caller's context back.
	const int prev_active_cpu = active_cpu;
	active_cpu = cpunum;

	switch (Machine->gamedrv->cpu[cpunum].cpu_type)
	{
	case CPU_M6502:
		m_cpu_6502[cpunum]->reset6502();
		break;
	case CPU_MZ80:
		m_cpu_z80[cpunum]->mz80reset();
		break;
	case CPU_6809:
		m_cpu_6809[cpunum]->reset6809();
		break;
	default:
		// Unknown/unsupported CPU type: do nothing
		break;
	}
	//Clear CPU Cyclecount.
	cyclecount[cpunum] = 0;
	//Clear CPU Reset Status
	LOG_INFO("Cpu reset status is %d", reset_cpu_status[cpunum]);
	reset_cpu_status[cpunum] = 0;
	//Reset any timers on that CPU.
	timer_cpu_reset(cpunum);

	// Machine-reset hook (after the core reset, as MAME's machine_reset runs after the CPUs).
	if (s_reset_callback[cpunum]) s_reset_callback[cpunum]();

	active_cpu = prev_active_cpu;
}

void cpu_reset_all()
{
	for (int x = 0; x < totalcpu; x++)
	{
		cpu_reset(x);
	}
}

void cpu_enable(int cpunum, int val)
{
	cpu_enabled[cpunum] = val;
}

void cpu_needs_reset(int cpunum)
{
	reset_cpu_status[cpunum] = 1;
}

void init_cpu_config()
{
	active_cpu = 0;
	watchdog_counter = 0;
	totalcpu = 0;

	for (int i = 0; i < MAX_CPU; ++i)
	{
		const MachineCPU& C = Machine->gamedrv->cpu[i];
		if (C.cpu_type == CPU_NONE || C.cpu_freq <= 0)
			continue;
		//To be removed
		interrupt_count[i] = 0;
		//Start with no pending interrupts
		interrupt_pending[i] = 0;
		//Start with all cpu's already reset
		reset_cpu_status[i] = 0;
		//Start with all cpu's interrupt enabled
		interrupt_enable[i] = 1;
		//Start with all cpu's enabled
		cpu_enabled[i] = 1;
		//Set CPU types (Driver will do this later)
		cpu_type = Machine->gamedrv->cpu[i].cpu_type;
		interrupt_vector[i] = 0xff;
		if (Machine->gamedrv->cpu[i].cpu_type)  totalcpu++;
		cyclecount[i] = 0;
	}
	watchdog_timer = timer_set(TIME_IN_HZ(4), 0, watchdog_callback);
	LOG_INFO("TOTAL CPU %d", totalcpu);
}

/***************************************************************************

Use this function to initialize, and later maintain, the watchdog. For
convenience, when the machine is reset, the watchdog is disabled. If you
call this function, the watchdog is initialized, and from that point
onwards, if you don't call it at least once every 10 video frames, the
machine will be reset.

*************************************************************************/
void watchdog_callback(int param)
{
	watchdog_counter++;
	if (watchdog_counter > 2) {
		LOG_INFO("warning: reset caused by the watchdog\n");
		cpu_reset_all();
		watchdog_counter = 0;
	}
}

void watchdog_reset_w(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite)
{
	timer_reset(watchdog_timer, TIME_IN_HZ(4));
}

UINT8 watchdog_reset_r(UINT32 address, struct MemoryReadByte* psMemRead)
{
	timer_reset(watchdog_timer, TIME_IN_HZ(4));
	return 0;
}

//Read Ram
UINT8 MRA_RAM(UINT32 address, struct MemoryReadByte* psMemRead)
{
	//LOG_INFO("Active CPU here is %d", active_cpu);
	//LOG_INFO("Address here is %x reading address %x data %x", address, address + psMemRead->lowAddr, Machine->memory_region[active_cpu][address + psMemRead->lowAddr]);
	return GI[active_cpu][address + psMemRead->lowAddr];
}

//Write Ram
void MWA_RAM(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite)
{
	//LOG_INFO("Address here is %x Writing address %x ", address, address + psMemWrite->lowAddr);

	GI[active_cpu][address + psMemWrite->lowAddr] = data;
	//LOG_INFO("Active CPU here is %d", active_cpu);
}

// Read Rom
UINT8 MRA_ROM(UINT32 address, struct MemoryReadByte* psMemRead)
{
	//LOG_INFO("Active CPU here is %d", active_cpu);
	//LOG_INFO("Address here is %x reading address %x data %x", address, address + psMemRead->lowAddr, Machine->memory_region[active_cpu][address + psMemRead->lowAddr]);
	return GI[active_cpu][address + psMemRead->lowAddr];
}

// Write Rom
void MWA_ROM(UINT32 address, UINT8 data, struct MemoryWriteByte* pMemWrite)
{
	//If logging add here
	//LOG_INFO("Attempted Rom Write? ");
}

// Read NOOP
UINT8 MRA_NOP(UINT32 address, struct MemoryReadByte* psMemRead)
{
	//If logging add here
	return 0;
}

// Write NOOP
void MWA_NOP(UINT32 address, UINT8 data, struct MemoryWriteByte* pMemWrite)
{
	//If logging add here
}
// Cycles since power-on for a CPU, including the cycles of the slice running now.
long long cpu_get_eterna_ticks(int cpunum)
{
	long long t = eterna_ticks[cpunum];
	if (Machine->gamedrv->cpu[cpunum].cpu_type == CPU_M6502 && m_cpu_6502[cpunum])
		t += m_cpu_6502[cpunum]->get6502ticks(0);
	else if (Machine->gamedrv->cpu[cpunum].cpu_type == CPU_6809 && m_cpu_6809[cpunum])
		t += m_cpu_6809[cpunum]->get6809ticks(0);
	return t;
}

// MAME-style scheduler().synchronize(): called from a memory-write handler, it ends the
// timeslice of the CPU that is running at the end of the instruction in progress, so the
// other CPU runs right away (Star Wars main <-> sound latches). Only the 6809 core can stop
// early; for the other cores this is a no-op.
void cpu_yield(void)
{
	if (active_cpu < 0 || active_cpu >= MAX_CPU) return;
	if (Machine->gamedrv->cpu[active_cpu].cpu_type == CPU_6809 && m_cpu_6809[active_cpu])
	{
		m_cpu_6809[active_cpu]->request_yield();
		s_cpu_yield_pending[active_cpu] = true;
	}
}
