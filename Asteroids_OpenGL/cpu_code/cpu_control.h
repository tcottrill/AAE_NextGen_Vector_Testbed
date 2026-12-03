#pragma once

#ifndef CPUINTF_H
#define CPUINTF_H


#include "cpu_fw.h"
#include "cpu_z80.h"
#include "cpu_6502.h"
#include "cpu_m6809.h"

#define CPU_NONE  0
#define CPU_M6502  1
#define CPU_MZ80  2
#define CPU_6809  3
#define CPU_68000 4
#define CPU_CCPU  5

#define MAX_IRQ_LINES 2

#define INT_TYPE_NONE 0
#define INT_TYPE_NMI  5
#define INT_TYPE_INT  6
#define INT_TYPE_68K1 1
#define INT_TYPE_68K2 2
#define INT_TYPE_68K3 3
#define INT_TYPE_68K4 4
#define INT_TYPE_68K5 5
#define INT_TYPE_68K6 6
#define INT_TYPE_68K7 7


constexpr auto CPU0 = 0;
constexpr auto CPU1 = 1;
constexpr auto CPU2 = 2;


#define READ_HANDLER(name)  static UINT8 name(UINT32 address, struct MemoryReadByte *psMemRead)
#define WRITE_HANDLER(name)  static void name(UINT32 address, UINT8 data, struct MemoryWriteByte *psMemWrite)
#define MEM_WRITE(name) struct MemoryWriteByte name[] = {
#define MEM_READ(name)  struct MemoryReadByte name[] = {
#define MEM_ADDR(start,end,routine) {start,end,routine, 0},
#define MEM_END {(UINT32) -1,(UINT32) -1,NULL}};

#define PORT_WRITE_HANDLER(name) static void name(UINT16 port, UINT8 data, struct z80PortWrite *pPW)
#define PORT_READ_HANDLER(name) static UINT16 name(UINT16 port, struct z80PortRead *pPR)
#define PORT_WRITE(name) struct z80PortWrite name[] = {
#define PORT_READ(name) struct z80PortRead name[] = {
#define PORT_ADDR(start,end,routine) {start,end,routine},
#define PORT_END {(UINT16) -1, (UINT16) -1,NULL}};


//TEMP

extern unsigned char* GI[4];
extern cpu_6502* m_cpu_6502[4];
extern cpu_m6809* m_cpu_6809[4];

void init6502(struct MemoryReadByte* read, struct MemoryWriteByte* write, int mem_top, int cpunum);
void init6809(struct MemoryReadByte* read, struct MemoryWriteByte* write, int cpunum);
extern void init_z80(struct MemoryReadByte *read, struct MemoryWriteByte *write, struct z80PortRead *portread, struct z80PortWrite *portwrite, int cpunum);

//Return the active CPU number
extern int get_current_cpu();
//Disable all interrupts on a CPU
extern void cpu_disable_interrupts(int cpunum, int val);
//Get the cyclecount for the current CPU
extern int cpu_getcycles(int reset);
//Clear the cyclecount for the current CPU
extern void cpu_clear_cyclecount(int cpunum);
//For sound CPU timing calc
extern void cpu_clear_cyclecount_eof();
//Enable or disable individual cpu's.
extern void cpu_enable(int cpunum, int val);
//Set the current CPU Context
extern void cpu_setcontext(int cpunum);
//Get the current CPU context
extern void cpu_getcontext(int cpunum);
//Immediate NMI
extern void cpu_do_nmi();
//Immediate Interrupt
extern void cpu_do_interrupt(int int_type);
//Schedule Interrupt NMI/INT
extern void cpu_set_interrupt(int cpunum, int int_type);
//Main CPU Runner
extern void cpu_run_all();
//Imm Reset
extern void cpu_reset(int cpunum);
//Schedule Reset
extern void cpu_needs_reset(int cpunum);
// Reset all
extern void cpu_reset_all();
//Clear Pending Interrupt
extern void cpu_clear_pending_int(int int_type, int cpunum);
//Init CPU Configuration
extern void init_cpu_config();
//Get current cycles for Sound Sync
extern int cpu_scale_by_cycles(int val);

extern void cpu_do_int_imm(int cpunum, int int_type);
// End the running CPU's timeslice after the current instruction (6809 only; MAME synchronize())
void cpu_yield(void);
// Run `callback` at the end of every cpu_reset(cpunum) (machine-reset hook); nullptr clears it
void cpu_set_reset_callback(int cpunum, void (*callback)());
// Cycles since power-on, including the slice now running
long long cpu_get_eterna_ticks(int cpunum);
void cpu_clear_pending_interrupts(int cpunum);
void interrupt_enable_w(UINT32 address, UINT8 data, struct MemoryWriteByte* pMemWrite);
void interrupt_vector_w(UINT16 address, UINT8 data, struct z80PortWrite* pPW);
extern void watchdog_reset_w(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite);
extern UINT8 watchdog_reset_r(UINT32 address, struct MemoryReadByte* psMemRead);
extern void watchdog_callback(int param);


//Read Ram
UINT8 MRA_RAM(UINT32 address, struct MemoryReadByte* psMemRead);
//Write Ram
void MWA_RAM(UINT32 address, UINT8 data, struct MemoryWriteByte* psMemWrite);
// Read Rom
UINT8 MRA_ROM(UINT32 address, struct MemoryReadByte* psMemRead);
// Write Rom
void MWA_ROM(UINT32 address, UINT8 data, struct MemoryWriteByte* pMemWrite);
// Read NOOP
UINT8 MRA_NOP(UINT32 address, struct MemoryReadByte* psMemRead);
// Write NOOP
void MWA_NOP(UINT32 address, UINT8 data, struct MemoryWriteByte* pMemWrite);


#endif
