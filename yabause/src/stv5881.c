/*  The 315-5881, the ST-V cartridges' decryption and decompression chip.
    Ported from MAME 0.289's src/mame/sega/315-5881_crypt.cpp:

    license:BSD-3-Clause
    copyright-holders:Andreas Naive, Olivier Galibert, David Haywood

    The tables are MAME's, unchanged; THIRD-PARTY-NOTICES.txt holds the licence. The stream cipher
    runs in counter mode over a 16-bit block cipher made of two 4-round Feistel networks. Each
    substream starts with an 18-bit header: a compressed flag and two lengths that multiply to
    the substream's size. A compressed substream is coded a line at a time, each line against
    the one before it. */

#include <string.h>
#include "stv5881.h"

#define BIT(v, b) (((v) >> (b)) & 1)
#define FN1GK 38
#define FN2GK 32
#define BUFFER_SIZE 2
#define LINE_SIZE 512
#define FLAG_COMPRESSED 0x20000

typedef struct
{
   u8 table[64];
   int inputs[6];   /* the input bits' positions, -1 for an input from the key alone */
   int outputs[2];  /* the output bits' positions */
} stv5881_sbox;

static const stv5881_sbox fn1_sboxes[4][4] = {
	{   // 1st round
		{
			{
				0,3,2,2,1,3,1,2,3,2,1,2,1,2,3,1,3,2,2,0,2,1,3,0,0,3,2,3,2,1,2,0,
				2,3,1,1,2,2,1,1,1,0,2,3,3,0,2,1,1,1,1,1,3,0,3,2,1,0,1,2,0,3,1,3,
			},
			{3,4,5,7,-1,-1},
			{0,4}
		},

		{
			{
				2,2,2,0,3,3,0,1,2,2,3,2,3,0,2,2,1,1,0,3,3,2,0,2,0,1,0,1,2,3,1,1,
				0,1,3,3,1,3,3,1,2,3,2,0,0,0,2,2,0,3,1,3,0,3,2,2,0,3,0,3,1,1,0,2,
			},
			{0,1,2,5,6,7},
			{1,6}
		},

		{
			{
				0,1,3,0,3,1,1,1,1,2,3,1,3,0,2,3,3,2,0,2,1,1,2,1,1,3,1,0,0,2,0,1,
				1,3,1,0,0,3,2,3,2,0,3,3,0,0,0,0,1,2,3,3,2,0,3,2,1,0,0,0,2,2,3,3,
			},
			{0,2,5,6,7,-1},
			{2,3}
		},

		{
			{
				3,2,1,2,1,2,3,2,0,3,2,2,3,1,3,3,0,2,3,0,3,3,2,1,1,1,2,0,2,2,0,1,
				1,3,3,0,0,3,0,3,0,2,1,3,2,1,0,0,0,1,1,2,0,1,0,0,0,1,3,3,2,0,3,3,
			},
			{1,2,3,4,6,7},
			{5,7}
		},
	},
	{   // 2nd round
		{
			{
				3,3,1,2,0,0,2,2,2,1,2,1,3,1,1,3,3,0,0,3,0,3,3,2,1,1,3,2,3,2,1,3,
				2,3,0,1,3,2,0,1,2,1,3,1,2,2,3,3,3,1,2,2,0,3,1,2,2,1,3,0,3,0,1,3,
			},
			{0,1,3,4,5,7},
			{0,4}
		},

		{
			{
				2,0,1,0,0,3,2,0,3,3,1,2,1,3,0,2,0,2,0,0,0,2,3,1,3,1,1,2,3,0,3,0,
				3,0,2,0,0,2,2,1,0,2,3,3,1,3,1,0,1,3,3,0,0,1,3,1,0,2,0,3,2,1,0,1,
			},
			{0,1,3,4,6,-1},
			{1,5}
		},

		{
			{
				2,2,2,3,1,1,0,1,3,3,1,1,2,2,2,0,0,3,2,3,3,0,2,1,2,2,3,0,1,3,0,0,
				3,2,0,3,2,0,1,0,0,1,2,2,3,3,0,2,2,1,3,1,1,1,1,2,0,3,1,0,0,2,3,2,
			},
			{1,2,5,6,7,6},
			{2,7}
		},

		{
			{
				0,1,3,3,3,1,3,3,1,0,2,0,2,0,0,3,1,2,1,3,1,2,3,2,2,0,1,3,0,3,3,3,
				0,0,0,2,1,1,2,3,2,2,3,1,1,2,0,2,0,2,1,3,1,1,3,3,1,1,3,0,2,3,0,0,
			},
			{2,3,4,5,6,7},
			{3,6}
		},
	},
	{   // 3rd round
		{
			{
				0,0,1,0,1,0,0,3,2,0,0,3,0,1,0,2,0,3,0,0,2,0,3,2,2,1,3,2,2,1,1,2,
				0,0,0,3,0,1,1,0,0,2,1,0,3,1,2,2,2,0,3,1,3,0,1,2,2,1,1,1,0,2,3,1,
			},
			{1,2,3,4,5,7},
			{0,5}
		},

		{
			{
				1,2,1,0,3,1,1,2,0,0,2,3,2,3,1,3,2,0,3,2,2,3,1,1,1,1,0,3,2,0,0,1,
				1,0,0,1,3,1,2,3,0,0,2,3,3,0,1,0,0,2,3,0,1,2,0,1,3,3,3,1,2,0,2,1,
			},
			{0,2,4,5,6,7},
			{1,6}
		},

		{
			{
				0,3,0,2,1,2,0,0,1,1,0,0,3,1,1,0,0,3,0,0,2,3,3,2,3,1,2,0,0,2,3,0,
				// unused?
				255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
			},
			{0,2,4,6,7,-1},
			{2,3}
		},

		{
			{
				0,0,1,0,0,1,0,2,3,3,0,3,3,2,3,0,2,2,2,0,3,2,0,3,1,0,0,3,3,0,0,0,
				2,2,1,0,2,0,3,2,0,0,3,1,3,3,0,0,2,1,1,2,1,0,1,1,0,3,1,2,0,2,0,3,
			},
			{0,1,2,3,6,-1},
			{4,7}
		},
	},
	{   // 4th round
		{
			{
				0,3,3,3,3,3,2,0,0,1,2,0,2,2,2,2,1,1,0,2,2,1,3,2,3,2,0,1,2,3,2,1,
				3,2,2,3,1,0,1,0,0,2,0,1,2,1,2,3,1,2,1,1,2,2,1,0,1,3,2,3,2,0,3,1,
			},
			{0,1,3,4,5,6},
			{0,5}
		},

		{
			{
				0,3,0,0,2,0,3,1,1,1,2,2,2,1,3,1,2,2,1,3,2,2,3,3,0,3,1,0,3,2,0,1,
				3,0,2,0,1,0,2,1,3,3,1,2,2,0,2,3,3,2,3,0,1,1,3,3,0,2,1,3,0,2,2,3,
			},
			{0,1,2,3,5,7},
			{1,7}
		},

		{
			{
				0,1,2,3,3,3,3,1,2,0,2,3,2,1,0,1,2,2,1,2,0,3,2,0,1,1,0,1,3,1,3,1,
				3,1,0,0,1,0,0,0,0,1,2,2,1,1,3,3,1,2,3,3,3,2,3,0,2,2,1,3,3,0,2,0,
			},
			{2,3,4,5,6,7},
			{2,3}
		},

		{
			{
				0,2,1,1,3,2,0,3,1,0,1,0,3,2,1,1,2,2,0,3,1,0,1,2,2,2,3,3,0,0,0,0,
				1,2,1,0,2,1,2,2,2,3,2,3,0,1,3,0,0,1,3,0,0,1,1,0,1,0,0,0,0,2,0,1,
			},
			{0,1,2,4,6,7},
			{4,6}
		},
	},
};


static const stv5881_sbox fn2_sboxes[4][4] = {
	{   // 1st round
		{
			{
				3,3,0,1,0,1,0,0,0,3,0,0,1,3,1,2,0,3,3,3,2,1,0,1,1,1,2,2,2,3,2,2,
				2,1,3,3,1,3,1,1,0,0,1,2,0,2,2,1,1,2,3,1,2,1,3,1,2,2,0,1,3,0,2,2,
			},
			{1,3,4,5,6,7},
			{0,7}
		},

		{
			{
				0,1,3,0,1,1,2,3,2,0,0,3,2,1,3,1,3,3,0,0,1,0,0,3,0,3,3,2,3,2,0,1,
				3,2,3,2,2,1,3,1,1,1,0,3,3,2,2,1,1,2,0,2,0,1,1,0,1,0,1,1,2,0,3,0,
			},
			{0,3,5,6,5,0},
			{1,2}
		},

		{
			{
				0,2,2,1,0,1,2,1,2,0,1,2,3,3,0,1,3,1,1,2,1,2,1,3,3,2,3,3,2,1,0,1,
				0,1,0,2,0,1,1,3,2,0,3,2,1,1,1,3,2,3,0,2,3,0,2,2,1,3,0,1,1,2,2,2,
			},
			{0,2,3,4,7,-1},
			{3,4}
		},

		{
			{
				2,3,1,3,2,0,1,2,0,0,3,3,3,3,3,1,2,0,2,1,2,3,0,2,0,1,0,3,0,2,1,0,
				2,3,0,1,3,0,3,2,3,1,2,0,3,1,1,2,0,3,0,0,2,0,2,1,2,2,3,2,1,2,3,1,
			},
			{1,2,5,6,-1,-1},
			{5,6}
		},
	},
	{   // 2nd round
		{
			{
				2,3,1,3,1,0,3,3,3,2,3,3,2,0,0,3,2,3,0,3,1,1,2,3,1,1,2,2,0,1,0,0,
				2,1,0,1,2,0,1,2,0,3,1,1,2,3,1,2,0,2,0,1,3,0,1,0,2,2,3,0,3,2,3,0,
			},
			{0,1,4,5,6,7},
			{0,7}
		},

		{
			{
				0,2,2,0,2,2,0,3,2,3,2,1,3,2,3,3,1,1,0,0,3,0,2,1,1,3,3,2,3,2,0,1,
				1,2,3,0,1,0,3,0,3,1,0,2,1,2,0,3,2,3,1,2,2,0,3,2,3,0,0,1,2,3,3,3,
			},
			{0,2,3,6,7,-1},
			{1,5}
		},

		{
			{
				1,0,3,0,0,1,2,1,0,0,1,0,0,0,2,3,2,2,0,2,0,1,3,0,2,0,1,3,2,3,0,1,
				1,2,2,2,1,3,0,3,0,1,1,0,3,2,3,3,2,0,0,3,1,2,1,3,3,2,1,0,2,1,2,3,
			},
			{2,3,4,6,7,2},
			{2,3}
		},

		{
			{
				2,3,1,3,1,1,2,3,3,1,1,0,1,0,2,3,2,1,0,0,2,2,0,1,0,2,2,2,0,2,1,0,
				3,1,2,3,1,3,0,2,1,0,1,0,0,1,2,2,3,2,3,1,3,2,1,1,2,0,2,1,3,3,1,0,
			},
			{1,2,3,4,5,6},
			{4,6}
		},
	},
	{   // 3rd round
		{
			{
				0,3,0,1,3,0,0,2,1,0,1,3,2,2,2,0,3,3,3,0,2,2,0,3,0,0,2,3,0,3,2,1,
				3,3,0,3,0,2,3,3,1,1,1,0,2,2,1,1,3,0,3,1,2,0,2,0,0,0,3,2,1,1,0,0,
			},
			{1,4,5,6,7,5},
			{0,5}
		},

		{
			{
				0,3,0,1,3,0,3,1,3,2,2,2,3,0,3,2,2,1,2,2,0,3,2,2,0,0,2,1,1,3,2,3,
				2,3,3,1,2,0,1,2,2,1,0,0,0,0,2,3,1,2,0,3,1,3,1,2,3,2,1,0,3,0,0,2,
			},
			{0,2,3,4,6,7},
			{1,7}
		},

		{
			{
				2,2,0,3,0,3,1,0,1,1,2,3,2,3,1,0,0,0,3,2,2,0,2,3,1,3,2,0,3,3,1,3,
				// unused?
				255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,
			},
			{1,2,4,7,2,-1},
			{2,4}
		},

		{
			{
				0,2,3,1,3,1,1,0,0,1,3,0,2,1,3,3,2,0,2,1,1,2,3,3,0,0,0,2,0,2,3,0,
				3,3,3,3,2,3,3,2,3,0,1,0,2,3,3,2,0,1,3,1,0,1,2,3,3,0,2,0,3,0,3,3,
			},
			{0,1,2,3,5,7},
			{3,6}
		},
	},
	{   // 4th round
		{
			{
				0,1,1,0,0,1,0,2,3,3,0,1,2,3,0,2,1,0,3,3,2,0,3,0,0,2,1,0,1,0,1,3,
				0,3,3,1,2,0,3,0,1,3,2,0,3,3,1,3,0,2,3,3,2,1,1,2,2,1,2,1,2,0,1,1,
			},
			{0,1,2,4,7,-1},
			{0,5}
		},

		{
			{
				2,0,0,2,3,0,2,3,3,1,1,1,2,1,1,0,0,2,1,0,0,3,1,0,0,3,3,0,1,0,1,2,
				0,2,0,2,0,1,2,3,2,1,1,0,3,3,3,3,3,3,1,0,3,0,0,2,0,3,2,0,2,2,0,1,
			},
			{0,1,3,5,6,-1},
			{1,3}
		},

		{
			{
				0,1,1,2,1,3,1,1,0,0,3,1,1,1,2,0,3,2,0,1,1,2,3,3,3,0,3,0,0,2,0,3,
				3,2,0,0,3,2,3,1,2,3,0,3,2,0,1,2,2,2,0,2,0,1,2,2,3,1,2,2,1,1,1,1,
			},
			{0,2,3,4,5,7},
			{2,7}
		},

		{
			{
				0,1,2,0,3,3,0,3,2,1,3,3,0,3,1,1,3,2,3,2,3,0,0,0,3,0,2,2,3,2,2,3,
				2,2,3,1,2,3,1,2,0,3,0,2,3,1,0,0,3,2,1,2,1,2,1,3,1,0,2,3,3,1,3,2,
			},
			{2,3,4,5,6,7},
			{4,6}
		},
	},
};

static const int fn1_game_key_scheduling[FN1GK][2] = {
	{1,29},  {1,71},  {2,4},   {2,54},  {3,8},   {4,56},  {4,73},  {5,11},
	{6,51},  {7,92},  {8,89},  {9,9},   {9,39},  {9,58},  {10,90}, {11,6},
	{12,64}, {13,49}, {14,44}, {15,40}, {16,69}, {17,15}, {18,23}, {18,43},
	{19,82}, {20,81}, {21,32}, {22,5},  {23,66}, {24,13}, {24,45}, {25,12},
	{25,35}, {26,61}, {27,10}, {27,59}, {28,25}, {29,86}
};

static const int fn2_game_key_scheduling[FN2GK][2] = {
	{0,0},   {1,3},   {2,11},  {3,20},  {4,22},  {5,23},  {6,29},  {7,38},
	{8,39},  {9,55},  {9,86},  {9,87},  {10,50}, {11,57}, {12,59}, {13,61},
	{14,63}, {15,67}, {16,72}, {17,83}, {18,88}, {19,94}, {20,35}, {21,17},
	{22,6},  {23,85}, {24,16}, {25,25}, {26,92}, {27,47}, {28,28}, {29,90}
};

static const int fn1_sequence_key_scheduling[20][2] = {
	{0,52},  {1,34},  {2,17},  {3,36}, {4,84},  {4,88},  {5,57},  {6,48},
	{6,68},  {7,76},  {8,83},  {9,30}, {10,22}, {10,41}, {11,38}, {12,55},
	{13,74}, {14,19}, {14,80}, {15,26}
};

static const int fn2_sequence_key_scheduling[16] = {77,34,8,42,36,27,69,66,13,9,79,31,49,7,24,64};

static const int fn2_middle_result_scheduling[16] = {1,10,44,68,74,78,81,95,2,4,30,40,41,51,53,58};
static const u8 trees[9][2][32] = {
	{
		{0x01,0x10,0x0f,0x05,0xc4,0x13,0x87,0x0a,0xcc,0x81,0xce,0x0c,0x86,0x0e,0x84,0xc2,
			0x11,0xc1,0xc3,0xcf,0x15,0xc8,0xcd,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
		{0xc7,0x02,0x03,0x04,0x80,0x06,0x07,0x08,0x09,0xc9,0x0b,0x0d,0x82,0x83,0x85,0xc0,
			0x12,0xc6,0xc5,0x14,0x16,0xca,0xcb,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
	},
	{
		{0x02,0x80,0x05,0x04,0x81,0x10,0x15,0x82,0x09,0x83,0x0b,0x0c,0x0d,0xdc,0x0f,0xde,
			0x1c,0xcf,0xc5,0xdd,0x86,0x16,0x87,0x18,0x19,0x1a,0xda,0xca,0xc9,0x1e,0xce,0xff,},
		{0x01,0x17,0x03,0x0a,0x08,0x06,0x07,0xc2,0xd9,0xc4,0xd8,0xc8,0x0e,0x84,0xcb,0x85,
			0x11,0x12,0x13,0x14,0xcd,0x1b,0xdb,0xc7,0xc0,0xc1,0x1d,0xdf,0xc3,0xc6,0xcc,0xff,},
	},
	{
		{0xc6,0x80,0x03,0x0b,0x05,0x07,0x82,0x08,0x15,0xdc,0xdd,0x0c,0xd9,0xc2,0x14,0x10,
			0x85,0x86,0x18,0x16,0xc5,0xc4,0xc8,0xc9,0xc0,0xcc,0xff,0xff,0xff,0xff,0xff,0xff,},
		{0x01,0x02,0x12,0x04,0x81,0x06,0x83,0xc3,0x09,0x0a,0x84,0x11,0x0d,0x0e,0x0f,0x19,
			0xca,0xc1,0x13,0xd8,0xda,0xdb,0x17,0xde,0xcd,0xcb,0xff,0xff,0xff,0xff,0xff,0xff,},
	},
	{
		{0x01,0x80,0x0d,0x04,0x05,0x15,0x83,0x08,0xd9,0x10,0x0b,0x0c,0x84,0x0e,0xc0,0x14,
			0x12,0xcb,0x13,0xca,0xc8,0xc2,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
		{0xc5,0x02,0x03,0x07,0x81,0x06,0x82,0xcc,0x09,0x0a,0xc9,0x11,0xc4,0x0f,0x85,0xd8,
			0xda,0xdb,0xc3,0xdc,0xdd,0xc1,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
	},
	{
		{0x01,0x80,0x06,0x0c,0x05,0x81,0xd8,0x84,0x09,0xdc,0x0b,0x0f,0x0d,0x0e,0x10,0xdb,
			0x11,0xca,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
		{0xc4,0x02,0x03,0x04,0xcb,0x0a,0x07,0x08,0xd9,0x82,0xc8,0x83,0xc0,0xc1,0xda,0xc2,
			0xc9,0xc3,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
	},
	{
		{0x01,0x02,0x06,0x0a,0x83,0x0b,0x07,0x08,0x09,0x82,0xd8,0x0c,0xd9,0xda,0xff,0xff,
			0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
		{0xc3,0x80,0x03,0x04,0x05,0x81,0xca,0xc8,0xdb,0xc9,0xc0,0xc1,0x0d,0xc2,0xff,0xff,
			0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
	},
	{
		{0x01,0x02,0x03,0x04,0x81,0x07,0x08,0xd8,0xda,0xd9,0xff,0xff,0xff,0xff,0xff,0xff,
			0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
		{0xc2,0x80,0x05,0xc9,0xc8,0x06,0x82,0xc0,0x09,0xc1,0xff,0xff,0xff,0xff,0xff,0xff,
			0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
	},
	{
		{0x01,0x80,0x04,0xc8,0xc0,0xd9,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
			0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
		{0xc1,0x02,0x03,0x81,0x05,0xd8,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
			0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
	},
	{
		{0x01,0xd8,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
			0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
		{0xc0,0x80,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
			0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,},
	},
};

/* The ST-V games' keys, from MAME 0.289's stv.cpp (ROM_PARAMETER ":315_5881:key") */
static const struct { const char *name; u32 key; } stv5881_keys[] =
{
   { "Astra SuperStars", 0x052e2901 },
   { "Final Fight Revenge", 0x0524ac01 },
   { "Steep Slope Sliders", 0x052b6901 },
   { "Tecmo World Cup '98", 0x05200913 },
   { "Touryuu Densetsu Elan Doree", 0x05226d41 },
};

u32 Stv5881Key(const char *name)
{
   size_t i;
   for (i = 0; i < sizeof(stv5881_keys) / sizeof(stv5881_keys[0]); i++)
      if (!strcmp(stv5881_keys[i].name, name))
         return stv5881_keys[i].key;
   return 0;
}

/* The chip's state; all of it goes in a save state */
typedef struct
{
   u32 key;
   u32 prot_cur_address;
   u16 subkey, dec_hist;
   u32 dec_header;
   u8 enc_ready;
   int buffer_pos, line_buffer_pos, line_buffer_size, buffer_bit, buffer_bit2;
   u8 buffer2[2];
   u16 buffer2a;
   int block_size, block_pos, block_numlines, done_compression;
   u8 buffer[BUFFER_SIZE];
   u8 line_buffer[2][LINE_SIZE];   /* the line being read and the one before it */
   u8 line_cur;
} stv5881_t;

static stv5881_t c;
static const u8 *c_rom;
static u32 c_rom_size;

/* The key schedules: the game key's part is fixed per game, the sequence key's per stream */
static u32 game_fn1[4], game_fn2[4], seq_fn1[4], seq_fn2[4];

static void ScheduleGameKey(void)
{
   int j;
   memset(game_fn1, 0, sizeof(game_fn1));
   memset(game_fn2, 0, sizeof(game_fn2));
   for (j = 0; j < FN1GK; ++j)
      if (BIT(c.key, fn1_game_key_scheduling[j][0]))
         game_fn1[fn1_game_key_scheduling[j][1] / 24] ^= 1u << (fn1_game_key_scheduling[j][1] % 24);
   for (j = 0; j < FN2GK; ++j)
      if (BIT(c.key, fn2_game_key_scheduling[j][0]))
         game_fn2[fn2_game_key_scheduling[j][1] / 24] ^= 1u << (fn2_game_key_scheduling[j][1] % 24);
}

static void ScheduleSequenceKey(void)
{
   int j;
   memcpy(seq_fn1, game_fn1, sizeof(seq_fn1));
   memcpy(seq_fn2, game_fn2, sizeof(seq_fn2));
   for (j = 0; j < 20; ++j)
      if (BIT(c.subkey, fn1_sequence_key_scheduling[j][0]))
         seq_fn1[fn1_sequence_key_scheduling[j][1] / 24] ^= 1u << (fn1_sequence_key_scheduling[j][1] % 24);
   for (j = 0; j < 16; ++j)
      if (BIT(c.subkey, j))
         seq_fn2[fn2_sequence_key_scheduling[j] / 24] ^= 1u << (fn2_sequence_key_scheduling[j] % 24);
}

static int FeistelFunction(int input, const stv5881_sbox *sboxes, u32 subkeys)
{
   int k, m, aux, result = 0;
   for (m = 0; m < 4; ++m)
   {
      for (k = 0, aux = 0; k < 6; ++k)
         if (sboxes[m].inputs[k] != -1)
            aux |= BIT(input, sboxes[m].inputs[k]) << k;
      aux = sboxes[m].table[(aux ^ subkeys) & 0x3f];
      for (k = 0; k < 2; ++k)
         result |= BIT(aux, k) << sboxes[m].outputs[k];
      subkeys >>= 6;
   }
   return result;
}

/* MAME's bitswap<16>: the result's bit 15 is v's bit b[0], down to bit 0 from b[15] */
static int Bitswap16(int v, const u8 *b)
{
   int i, r = 0;
   for (i = 0; i < 16; i++)
      r |= BIT(v, b[i]) << (15 - i);
   return r;
}

static const u8 swap_counter[16] = { 5, 12, 14, 13, 9, 3, 6, 4, 8, 1, 15, 11, 0, 7, 10, 2 };
static const u8 swap_data_in[16] = { 14, 3, 8, 12, 13, 7, 15, 4, 6, 2, 9, 5, 11, 0, 1, 10 };
static const u8 swap_data_out[16] = { 15, 7, 6, 14, 13, 12, 5, 4, 3, 2, 11, 10, 9, 1, 0, 8 };

static u16 BlockDecrypt(u16 counter, u16 data)
{
   int j, aux, A, B, middle_result;
   u32 fn1[4], fn2[4];

   memcpy(fn1, seq_fn1, sizeof(fn1));
   memcpy(fn2, seq_fn2, sizeof(fn2));

   /* The first network: the counter gives the middle result */
   aux = Bitswap16(counter, swap_counter);
   B = aux >> 8;
   A = (aux & 0xff) ^ FeistelFunction(B, fn1_sboxes[0], fn1[0]);
   B ^= FeistelFunction(A, fn1_sboxes[1], fn1[1]);
   A ^= FeistelFunction(B, fn1_sboxes[2], fn1[2]);
   B ^= FeistelFunction(A, fn1_sboxes[3], fn1[3]);
   middle_result = (B << 8) | A;

   for (j = 0; j < 16; ++j)
      if (BIT(middle_result, j))
         fn2[fn2_middle_result_scheduling[j] / 24] ^= 1u << (fn2_middle_result_scheduling[j] % 24);

   /* The second network: the encrypted word */
   aux = Bitswap16(data, swap_data_in);
   B = aux >> 8;
   A = (aux & 0xff) ^ FeistelFunction(B, fn2_sboxes[0], fn2[0]);
   B ^= FeistelFunction(A, fn2_sboxes[1], fn2[1]);
   A ^= FeistelFunction(B, fn2_sboxes[2], fn2[2]);
   B ^= FeistelFunction(A, fn2_sboxes[3], fn2[3]);
   return (u16)Bitswap16((B << 8) | A, swap_data_out);
}

/* The encrypted word at addr: the bus word at 0x02000000 + 2 * addr, bytes swapped */
static u16 ReadEncrypted(u32 addr)
{
   u32 o = (addr * 2) & 0x0FFFFFFE;
   if (!c_rom || o + 1 >= c_rom_size)
      return 0xFFFF;
   return (u16)((c_rom[o + 1] << 8) | c_rom[o]);
}

static u16 GetDecrypted16(void)
{
   u16 enc = ReadEncrypted(c.prot_cur_address);
   u16 dec = BlockDecrypt((u16)c.prot_cur_address, enc);
   u16 res = (dec & 3) | (c.dec_hist & 0xfffc);
   c.dec_hist = dec;
   c.prot_cur_address++;
   return res;
}

static void EncStart(void)
{
   int blocky;
   c.block_pos = 0;
   c.done_compression = 0;
   c.buffer_pos = BUFFER_SIZE;
   /* Bits left over in the decompression buffer begin the next header (Tecmo World Cup '98) */
   if (c.buffer_bit2 < 14)
      c.dec_header = (u32)(c.buffer2a & 0x0003) << 16;
   else
   {
      c.dec_hist = 0;
      c.dec_header = (u32)GetDecrypted16() << 16;
   }
   c.dec_header |= GetDecrypted16();

   c.block_numlines = (int)(c.dec_header & 0x000000ff) + 1;
   blocky = (int)((c.dec_header & 0x0001ff00) >> 8) + 1;
   c.block_size = c.block_numlines * blocky;
   if (c.dec_header & FLAG_COMPRESSED)
   {
      c.line_buffer_size = blocky;
      c.line_buffer_pos = c.line_buffer_size;
      c.buffer_bit = 7;
      c.buffer_bit2 = 15;
   }
   c.enc_ready = 1;
}

static void EncFill(void)
{
   int i;
   for (i = 0; i != BUFFER_SIZE; i += 2)
   {
      u16 val = GetDecrypted16();
      c.buffer[i] = (u8)val;
      c.buffer[i + 1] = (u8)(val >> 8);
      c.block_pos += 2;
      if (!(c.dec_header & FLAG_COMPRESSED) && c.block_pos == c.block_size)
         EncStart();
   }
   c.buffer_pos = 0;
}

static int GetCompressedBit(void)
{
   int res;
   if (c.buffer_bit2 == 15)
   {
      c.buffer_bit2 = 0;
      c.buffer2a = GetDecrypted16();
      c.buffer2[0] = (u8)c.buffer2a;
      c.buffer2[1] = (u8)(c.buffer2a >> 8);
      c.buffer_pos = 0;
   }
   else
      c.buffer_bit2++;
   res = (c.buffer2[(c.buffer_pos & 1) ^ 1] >> c.buffer_bit) & 1;
   c.buffer_bit--;
   if (c.buffer_bit == -1)
   {
      c.buffer_bit = 7;
      c.buffer_pos++;
   }
   return res;
}

/* Decodes the next line; each code repeats a byte from the stream or copies from the line before */
static void LineFill(void)
{
   static const int offsets[4] = { 0, 1, 0, -1 };
   u8 *lp = c.line_buffer[c.line_cur];       /* the line before */
   u8 *lc = c.line_buffer[c.line_cur ^ 1];   /* the line being made */
   int i;

   c.line_cur ^= 1;
   c.line_buffer_pos = 0;
   for (i = 0; i != c.line_buffer_size;)
   {
      /* The tree: 0 at the line's start, 1 inside it, 2-9 in its last 7 bytes */
      int slot = i ? i < c.line_buffer_size - 7 ? 1 : (i & 7) + 1 : 0;
      u32 tmp = 0;
      while (!(tmp & 0x80))
         tmp = trees[slot][GetCompressedBit()][tmp];
      if (tmp != 0xff)
      {
         int count = (int)(tmp & 7) + 1, j;
         if (tmp & 0x40)
         {
            int offset = offsets[(tmp & 0x18) >> 3];
            for (j = 0; j != count; j++)
            {
               lc[i ^ 1] = lp[((i + offset) % c.line_buffer_size) ^ 1];
               i++;
            }
         }
         else
         {
            u8 byte = 0;
            for (j = 0; j < 8; j++)
               byte = (u8)((byte << 1) | GetCompressedBit());
            for (j = 0; j != count; j++)
               lc[(i++) ^ 1] = byte;
         }
      }
   }
   c.block_pos++;
   if (c.block_numlines == c.block_pos)
      c.done_compression = 1;
}

u16 Stv5881Read(void)
{
   const u8 *base;
   if (!c.enc_ready)
      EncStart();
   if (c.dec_header & FLAG_COMPRESSED)
   {
      if (c.line_buffer_pos == c.line_buffer_size)
      {
         if (c.done_compression == 1)
            EncStart();
         LineFill();
      }
      base = c.line_buffer[c.line_cur] + c.line_buffer_pos;
      c.line_buffer_pos += 2;
   }
   else
   {
      if (c.buffer_pos == BUFFER_SIZE)
         EncFill();
      base = c.buffer + c.buffer_pos;
      c.buffer_pos += 2;
   }
   /* MAME's do_decrypt gives base[0] high; the ST-V hookup swaps the bytes for the bus */
   return (u16)((base[1] << 8) | base[0]);
}

void Stv5881SetAddrLow(u16 val)
{
   c.prot_cur_address = (c.prot_cur_address & 0xffff0000) | val;
   c.enc_ready = 0;
}

void Stv5881SetAddrHigh(u16 val)
{
   c.prot_cur_address = (c.prot_cur_address & 0x0000ffff) | ((u32)val << 16);
   c.enc_ready = 0;
   c.buffer_bit = 7;
   c.buffer_bit2 = 15;
}

void Stv5881SetSubkey(u16 val)
{
   c.subkey = val;
   c.enc_ready = 0;
   ScheduleSequenceKey();
}

void Stv5881Reset(u32 key, const u8 *rom, u32 rom_size)
{
   memset(&c, 0, sizeof(c));
   c.key = key;
   c_rom = rom;
   c_rom_size = rom_size;
   ScheduleGameKey();
   ScheduleSequenceKey();
}

int Stv5881StateSize(void)
{
   return (int)sizeof(c);
}

void Stv5881StateSave(u8 *out)
{
   memcpy(out, &c, sizeof(c));
}

void Stv5881StateLoad(const u8 *in)
{
   memcpy(&c, in, sizeof(c));
   ScheduleGameKey();
   ScheduleSequenceKey();
}
