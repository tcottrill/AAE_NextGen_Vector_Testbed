#pragma once


struct MemoryReadByte
{
	unsigned int lowAddr;
	unsigned int highAddr;
	unsigned char(*memoryCall)(unsigned int, struct MemoryReadByte*);
	void* pUserArea;
};

struct MemoryWriteByte
{
	unsigned int lowAddr;
	unsigned int highAddr;
	void(*memoryCall)(unsigned int, unsigned char, struct MemoryWriteByte *);
	void *pUserArea;
};

struct z80PortRead
{
	unsigned short lowIoAddr;
	unsigned short highIoAddr;
	unsigned short(*IOCall)(unsigned short, struct z80PortRead*);
	void* pUserArea;
};

struct z80PortWrite
{
	unsigned short lowIoAddr;
	unsigned short highIoAddr;
	void(*IOCall)(unsigned short, unsigned char, struct z80PortWrite*);
	void* pUserArea;
};