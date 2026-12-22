/**
 * glN64_GX - TEV_combiner.cpp
 * Copyright (C) 2008, 2009 sepp256 (Port to Wii/Gamecube/PS3)
 *
 * glN64 homepage: http://gln64.emulation64.com
 * Wii64 homepage: http://www.emulatemii.com
 * email address: sepp256@gmail.com
 *
**/

//#ifdef __GX__
#include <gccore.h>
#include "../gui/DEBUG.h"
#include <stdio.h>
//#endif // __GX__

//#ifndef __LINUX__
//# include <windows.h>
//#else
# include "../main/winlnxdefs.h"
# include <stdlib.h> // malloc()
# include <malloc.h> // memalign()

# ifndef max
#  define max(a,b) ((a) > (b) ? (a) : (b))
# endif
//#endif
#include "OpenGL.h"
#include "Combiner.h"
#include "TEV_combiner.h"

#define NULL_CONST_REG 4
#define MAX_K_REGS 4

static TEVconstantRegs TEVconstRegs[] =
{ //  Load_Const	Color_RGB_input		Color_A_input		Alpha_A_input
	{ GX_KCOLOR0,	GX_TEV_KCSEL_K0,	GX_TEV_KCSEL_K0_A,	GX_TEV_KASEL_K0_A }, //Konst0
	{ GX_KCOLOR1,	GX_TEV_KCSEL_K1,	GX_TEV_KCSEL_K1_A,	GX_TEV_KASEL_K1_A }, //Konst1
	{ GX_KCOLOR2,	GX_TEV_KCSEL_K2,	GX_TEV_KCSEL_K2_A,	GX_TEV_KASEL_K2_A }, //Konst2
	{ GX_KCOLOR3,	GX_TEV_KCSEL_K3,	GX_TEV_KCSEL_K3_A,	GX_TEV_KASEL_K3_A }  //Konst3
};

static TEVCombinerArg TEVArgs[] =
{	//TEV_inpType,	TEV_colorIn,	TEV_alphaIn,	TEV_TexCoordMap,KonstAAA
	// CMB - Combined color
	{ TEV_CMB,		GX_CC_CPREV,	GX_CA_APREV,	GX_TEXMAP_NULL,	FALSE },
	// T0
	{ TEV_TEX,		GX_CC_TEXC,		GX_CA_TEXA,		GX_TEXMAP0,		FALSE },
	// T1
	{ TEV_TEX,		GX_CC_TEXC,		GX_CA_TEXA,		GX_TEXMAP1,		FALSE },
	// PRIM
	{ TEV_PRIM,		GX_CC_C1,		GX_CA_A1,		GX_TEXMAP_NULL,	FALSE },
	// SHADE
	{ TEV_SHADE,	GX_CC_RASC,		GX_CA_RASA,		GX_TEXMAP_NULL, FALSE },
	// ENV
	{ TEV_ENV,		GX_CC_C2,		GX_CA_A2,		GX_TEXMAP_NULL, FALSE },
	// CENTER
	{ TEV_CENTER,	GX_CC_KONST,	GX_CA_KONST,	GX_TEXMAP_NULL, FALSE },
	// SCALE
	{ TEV_SCALE,	GX_CC_KONST,	GX_CA_KONST,	GX_TEXMAP_NULL, FALSE },
	// CMBALPHA
	{ TEV_CMB,		GX_CC_APREV,	GX_CA_APREV,	GX_TEXMAP_NULL, FALSE },
	// T0ALPHA
	{ TEV_TEX,		GX_CC_TEXA,		GX_CA_TEXA,		GX_TEXMAP0,		FALSE },
	// T1ALPHA
	{ TEV_TEX,		GX_CC_TEXA,		GX_CA_TEXA,		GX_TEXMAP1,		FALSE },
	// PRIMALPHA
	{ TEV_PRIM,		GX_CC_A1,		GX_CA_A1,		GX_TEXMAP_NULL,	FALSE },
	// SHADEALPHA
	{ TEV_SHADE,	GX_CC_RASA,		GX_CA_RASA,		GX_TEXMAP_NULL,	FALSE },
	// ENVALPHA
	{ TEV_ENV,		GX_CC_A2,		GX_CA_A2,		GX_TEXMAP_NULL,	FALSE },
	// LODFRAC
	{ TEV_LODFRAC,	GX_CC_ZERO,		GX_CA_ZERO,		GX_TEXMAP_NULL,	FALSE },
	// PRIMLODFRAC
	{ TEV_PRIMLODFRAC, GX_CC_KONST,	GX_CA_KONST,	GX_TEXMAP_NULL,	FALSE },
	// NOISE
	{ TEV_TEX,		GX_CC_TEXC,		GX_CA_TEXA,		GX_TEXMAP3,		FALSE },
	// K4
	{ TEV_K4,		GX_CC_KONST,	GX_CA_KONST,	GX_TEXMAP_NULL,	FALSE },
	// K5
	{ TEV_K5,		GX_CC_KONST,	GX_CA_KONST,	GX_TEXMAP_NULL,	FALSE },
	// ONE			set Kreg for alpha
	{ TEV_ONE,		GX_CC_ONE,		GX_CA_KONST,	GX_TEXMAP_NULL,	FALSE },
	// ZERO
	{ TEV_ZERO,		GX_CC_ZERO,		GX_CA_ZERO,		GX_TEXMAP_NULL,	FALSE }
};

// Konst needs of the args of a stage, in place of a TEV constant index
#define TEV_NOKONST		0xFF	// no konst
#define TEV_KONE		0xFE	// alpha ONE: GX_CA_KONST with KASEL_1
#define TEV_KCONFLICT	0xFD	// args needing different konsts
// Args of a stage needing different textures (texmaps are 0..7, GX_TEXMAP_NULL 0xFF)
#define TEV_TEXCONFLICT	0xFE

// A combiner is compiled into scratch space first: it is only kept if it fits
//   in the hardware's stages, less one for the Z texture
#define TEV_BUILD_STAGES	64

static struct
{
	u8 TEVconstant[TEV_MAX_CONST];
	u8 numConst;
	bool overflow;
	TEVCombinerStage TEVstage[TEV_BUILD_STAGES];
} TEVb;

static inline bool TEV_isConst( int arg )
{
	return TEVArgs[arg].TEV_inpType < TEV_MAX_CONST;
}

static inline u8 TEV_argKonst( int arg, bool alpha )
{
	if (arg < 0) return TEV_NOKONST;
	if (TEV_isConst( arg )) return TEVArgs[arg].TEV_inpType;
	// Alpha has no hardwired one: it's the konst input, set to 1
	if (alpha && (arg == ONE)) return TEV_KONE;
	return TEV_NOKONST;
}

static inline u8 TEV_argTex( int arg )
{
	return (arg < 0) ? GX_TEXMAP_NULL : TEVArgs[arg].TEV_TexCoordMap;
}

// The konst the args of one stage need (TEV_KCONFLICT if more than one)
static u8 TEV_stageKonst( bool alpha, int p1, int p2 = -1, int p3 = -1 )
{
	u8 k[3] = { TEV_argKonst( p1, alpha ), TEV_argKonst( p2, alpha ), TEV_argKonst( p3, alpha ) };
	u8 r = TEV_NOKONST;
	for (int i = 0; i < 3; i++)
	{
		if (k[i] == TEV_NOKONST || k[i] == r) continue;
		if (r != TEV_NOKONST) return TEV_KCONFLICT;
		r = k[i];
	}
	return r;
}

// The texture the args of one stage need (TEV_TEXCONFLICT if more than one)
static u8 TEV_stageTex( int p1, int p2 = -1, int p3 = -1 )
{
	u8 t[3] = { TEV_argTex( p1 ), TEV_argTex( p2 ), TEV_argTex( p3 ) };
	u8 r = GX_TEXMAP_NULL;
	for (int i = 0; i < 3; i++)
	{
		if (t[i] == GX_TEXMAP_NULL || t[i] == r) continue;
		if (r != GX_TEXMAP_NULL) return TEV_TEXCONFLICT;
		r = t[i];
	}
	return r;
}

// The first texture of the args (where they conflict, the others are lost)
static u8 TEV_firstTex( int p1, int p2, int p3 )
{
	int p[3] = { p1, p2, p3 };
	for (int i = 0; i < 3; i++)
		if (TEV_argTex( p[i] ) != GX_TEXMAP_NULL)
			return TEV_argTex( p[i] );
	return GX_TEXMAP_NULL;
}

// The first TEV constant of the args, else ONE (alpha), else none
static u8 TEV_firstKonst( bool alpha, int p1, int p2, int p3 )
{
	int p[3] = { p1, p2, p3 };
	u8 one = TEV_NOKONST;
	for (int i = 0; i < 3; i++)
	{
		u8 k = TEV_argKonst( p[i], alpha );
		if (k < TEV_MAX_CONST) return k;
		if (k == TEV_KONE) one = k;
	}
	return one;
}

static void TEV_setKonst( TEVCombinerStage *s, u8 konst, bool alpha, bool aaa )
{
	if (alpha) s->tevKAlphaSel = GX_TEV_KASEL_1;
	else       s->tevKColSel = GX_TEV_KCSEL_1;

	if (konst >= TEV_MAX_CONST)
		return;

	if (TEVb.TEVconstant[konst] == NULL_CONST_REG)
	{
		if (TEVb.numConst >= MAX_K_REGS)
			return;
		TEVb.TEVconstant[konst] = TEVb.numConst++;
	}
	const TEVconstantRegs *r = &TEVconstRegs[TEVb.TEVconstant[konst]];
	if (alpha) s->tevKAlphaSel = r->selA_A;
	else       s->tevKColSel = aaa ? r->selC_AAA : r->selC_RGB;
}

static inline void TEV_setTex( TEVCombinerStage *s, u8 tex )
{
	if (tex != GX_TEXMAP_NULL && s->texmap == GX_TEXMAP_NULL)
	{
		s->texcoord = tex;
		s->texmap = tex;
	}
}

// stage: out = d op ((1 - c)*a + c*b), for alpha; the texture and konst are
//   those of the combiner args p1..p3
static void TEV_setAlpha( u8 stage, u8 a, u8 b, u8 c, u8 d, u8 op, u8 out, int p1 = -1, int p2 = -1, int p3 = -1 )
{
	if (stage >= TEV_BUILD_STAGES) { TEVb.overflow = true; return; }
	TEVCombinerStage *s = &TEVb.TEVstage[stage];
	s->alphaA = a;
	s->alphaB = b;
	s->alphaC = c;
	s->alphaD = d;
	s->alphaTevop = op;
	s->alphaTevRegOut = out;
	s->color = GX_COLOR0A0;
	TEV_setTex( s, TEV_firstTex( p1, p2, p3 ) );
	TEV_setKonst( s, TEV_firstKonst( true, p1, p2, p3 ), true, false );
}

static void TEV_setColor( u8 stage, u8 a, u8 b, u8 c, u8 d, u8 op, u8 out, bool aaa, int p1 = -1, int p2 = -1, int p3 = -1 )
{
	if (stage >= TEV_BUILD_STAGES) { TEVb.overflow = true; return; }
	TEVCombinerStage *s = &TEVb.TEVstage[stage];
	s->colorA = a;
	s->colorB = b;
	s->colorC = c;
	s->colorD = d;
	s->colorTevop = op;
	s->colorTevRegOut = out;
	s->color = GX_COLOR0A0;
	TEV_setTex( s, TEV_firstTex( p1, p2, p3 ) );
	TEV_setKonst( s, TEV_firstKonst( false, p1, p2, p3 ), false, aaa );
}

// A stage passing the previous stage's output through
static void TEV_skipAlpha( u8 stage )
{
	if (stage >= TEV_BUILD_STAGES) { TEVb.overflow = true; return; }
	TEVCombinerStage *s = &TEVb.TEVstage[stage];
	s->alphaA = GX_CA_ZERO;
	s->alphaB = GX_CA_ZERO;
	s->alphaC = GX_CA_ZERO;
	s->alphaD = (stage == GX_TEVSTAGE0) ? GX_CA_ZERO : GX_CA_APREV;
	s->alphaTevop = GX_TEV_ADD;
	s->alphaTevRegOut = GX_TEVPREV;
	s->tevKAlphaSel = GX_TEV_KASEL_1;
}

static void TEV_skipColor( u8 stage )
{
	if (stage >= TEV_BUILD_STAGES) { TEVb.overflow = true; return; }
	TEVCombinerStage *s = &TEVb.TEVstage[stage];
	s->colorA = GX_CC_ZERO;
	s->colorB = GX_CC_ZERO;
	s->colorC = GX_CC_ZERO;
	s->colorD = (stage == GX_TEVSTAGE0) ? GX_CC_ZERO : GX_CC_CPREV;
	s->colorTevop = GX_TEV_ADD;
	s->colorTevRegOut = GX_TEVPREV;
	s->tevKColSel = GX_TEV_KCSEL_1;
}

// Alpha is compiled first in each cycle and color fits around its textures:
//   skip the stages that already sample a different texture
static void TEV_alignColor( u8 &stage, int p1, int p2 = -1, int p3 = -1 )
{
	u8 tex = TEV_firstTex( p1, p2, p3 );
	if (tex == GX_TEXMAP_NULL)
		return;
	while ((stage < TEV_BUILD_STAGES) &&
	       (TEVb.TEVstage[stage].texmap != GX_TEXMAP_NULL) &&
	       (TEVb.TEVstage[stage].texmap != tex))
		TEV_skipColor( stage++ );
	if (stage >= TEV_BUILD_STAGES)
		TEVb.overflow = true;
}

static inline void TEV_clampAlpha( u8 stage )
{
	if (stage < TEV_BUILD_STAGES) TEVb.TEVstage[stage].alphaClamp = GX_ENABLE;
}

static inline void TEV_clampColor( u8 stage )
{
	if (stage < TEV_BUILD_STAGES) TEVb.TEVstage[stage].colorClamp = GX_ENABLE;
}

// Whether an op from 'from' on reads v1 or v2
static bool TEV_opsRead( CombinerStage *st, int from, int v1, int v2 )
{
	for (int k = from; k < st->numOps; k++)
	{
		CombinerOp *o = &st->op[k];
		if (o->param1 == v1 || o->param1 == v2)
			return true;
		if ((o->op == INTER) &&
		    (o->param2 == v1 || o->param2 == v2 || o->param3 == v1 || o->param3 == v2))
			return true;
	}
	return false;
}

// Whether args can share a stage: one texture, one konst
static inline bool TEV_canFuse( bool alpha, int p1, int p2, int p3 = -1 )
{
	return (TEV_stageTex( p1, p2, p3 ) != TEV_TEXCONFLICT) &&
	       (TEV_stageKonst( alpha, p1, p2, p3 ) != TEV_KCONFLICT);
}

// Ops the generic path takes a stage each for, fused into one stage: a load
//   with the ops after it (p*q + r, p*q, p + q, p - q, and the first stage
//   of the exact (p - B)*C + D), and a multiply with an add (A0*q + r). The
//   result is the same: no intermediate value is clamped or leaves 0..1.
//   Returns the number of ops taken, 0 for none
static int TEV_fuseAlpha( CombinerStage *st, int j, u8 &cur, u8 &prod, bool exact )
{
	CombinerOp *op = &st->op[j];
	int left = st->numOps - j;
	if (left < 2)
		return 0;

	if (op[0].op == LOAD)
	{
		int p = op[0].param1;
		if (op[1].op == SUB)
		{
			int q = op[1].param1;
			if (exact && (left >= 4) && (op[2].op == MUL) && (op[3].op == ADD))
			{
				int C = op[2].param1, D = op[3].param1;
				if ((q == ONE) || !TEV_canFuse( true, p, C, D ) || !TEV_canFuse( true, q, C ))
					return 0;
				//A0 = D + p*C
				TEV_setAlpha( cur, GX_CA_ZERO, TEVArgs[p].TEV_alphaIn, TEVArgs[C].TEV_alphaIn, TEVArgs[D].TEV_alphaIn,
					GX_TEV_ADD, GX_TEVREG0, p, C, D );
				prod = cur++;
				//A0 = A0 - q*C
				TEV_setAlpha( cur, GX_CA_ZERO, TEVArgs[q].TEV_alphaIn, TEVArgs[C].TEV_alphaIn, GX_CA_A0,
					GX_TEV_SUB, GX_TEVREG0, q, C );
				prod = cur++;
				return 4;
			}
			// 1 - q has its own form
			if ((p == ONE) || !TEV_canFuse( true, p, q ))
				return 0;
			//A0 = p - q
			TEV_setAlpha( cur, TEVArgs[q].TEV_alphaIn, GX_CA_ZERO, GX_CA_ZERO, TEVArgs[p].TEV_alphaIn,
				GX_TEV_SUB, GX_TEVREG0, p, q );
			prod = cur++;
			return 2;
		}
		if (op[1].op == MUL)
		{
			int q = op[1].param1;
			if ((left >= 3) && (op[2].op == ADD) && TEV_canFuse( true, p, q, op[2].param1 ))
			{
				int r = op[2].param1;
				//A0 = r + p*q
				TEV_setAlpha( cur, GX_CA_ZERO, TEVArgs[p].TEV_alphaIn, TEVArgs[q].TEV_alphaIn, TEVArgs[r].TEV_alphaIn,
					GX_TEV_ADD, GX_TEVREG0, p, q, r );
				prod = cur++;
				return 3;
			}
			if (!TEV_canFuse( true, p, q ))
				return 0;
			//A0 = p*q
			TEV_setAlpha( cur, GX_CA_ZERO, TEVArgs[p].TEV_alphaIn, TEVArgs[q].TEV_alphaIn, GX_CA_ZERO,
				GX_TEV_ADD, GX_TEVREG0, p, q );
			prod = cur++;
			return 2;
		}
		if (op[1].op == ADD)
		{
			int q = op[1].param1;
			if (!TEV_canFuse( true, p, q ))
				return 0;
			//A0 = q + p
			TEV_setAlpha( cur, TEVArgs[p].TEV_alphaIn, GX_CA_ZERO, GX_CA_ZERO, TEVArgs[q].TEV_alphaIn,
				GX_TEV_ADD, GX_TEVREG0, p, q );
			prod = cur++;
			return 2;
		}
		return 0;
	}

	if ((j > 0) && (op[0].op == MUL) && (op[1].op == ADD))
	{
		int p = op[0].param1, q = op[1].param1;
		if (!TEV_canFuse( true, p, q ))
			return 0;
		//A0 = q + A0*p
		TEV_clampAlpha( prod );
		TEV_setAlpha( cur, GX_CA_ZERO, GX_CA_A0, TEVArgs[p].TEV_alphaIn, TEVArgs[q].TEV_alphaIn,
			GX_TEV_ADD, GX_TEVREG0, p, q );
		prod = cur++;
		return 2;
	}
	return 0;
}

// As TEV_fuseAlpha, for color
static int TEV_fuseColor( CombinerStage *st, int j, u8 &cur, u8 &prod, bool exact )
{
	CombinerOp *op = &st->op[j];
	int left = st->numOps - j;
	if (left < 2)
		return 0;

	if (op[0].op == LOAD)
	{
		int p = op[0].param1;
		if (op[1].op == SUB)
		{
			int q = op[1].param1;
			if (exact && (left >= 4) && (op[2].op == MUL) && (op[3].op == ADD))
			{
				int C = op[2].param1, D = op[3].param1;
				if (((q == K4) && (C == K5)) || !TEV_canFuse( false, p, C, D ) || !TEV_canFuse( false, q, C ))
					return 0;
				//C0 = D + p*C
				TEV_alignColor( cur, p, C, D );
				TEV_setColor( cur, GX_CC_ZERO, TEVArgs[p].TEV_colorIn, TEVArgs[C].TEV_colorIn, TEVArgs[D].TEV_colorIn,
					GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA || TEVArgs[C].KonstAAA || TEVArgs[D].KonstAAA, p, C, D );
				prod = cur++;
				//C0 = C0 - q*C
				TEV_alignColor( cur, q, C );
				TEV_setColor( cur, GX_CC_ZERO, TEVArgs[q].TEV_colorIn, TEVArgs[C].TEV_colorIn, GX_CC_C0,
					GX_TEV_SUB, GX_TEVREG0, TEVArgs[q].KonstAAA || TEVArgs[C].KonstAAA, q, C );
				prod = cur++;
				return 4;
			}
			if ((p == ONE) || !TEV_canFuse( false, p, q ))
				return 0;
			//C0 = p - q
			TEV_alignColor( cur, p, q );
			TEV_setColor( cur, TEVArgs[q].TEV_colorIn, GX_CC_ZERO, GX_CC_ZERO, TEVArgs[p].TEV_colorIn,
				GX_TEV_SUB, GX_TEVREG0, TEVArgs[p].KonstAAA || TEVArgs[q].KonstAAA, p, q );
			prod = cur++;
			return 2;
		}
		if (op[1].op == MUL)
		{
			int q = op[1].param1;
			if ((left >= 3) && (op[2].op == ADD) && TEV_canFuse( false, p, q, op[2].param1 ))
			{
				int r = op[2].param1;
				//C0 = r + p*q
				TEV_alignColor( cur, p, q, r );
				TEV_setColor( cur, GX_CC_ZERO, TEVArgs[p].TEV_colorIn, TEVArgs[q].TEV_colorIn, TEVArgs[r].TEV_colorIn,
					GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA || TEVArgs[q].KonstAAA || TEVArgs[r].KonstAAA, p, q, r );
				prod = cur++;
				return 3;
			}
			if (!TEV_canFuse( false, p, q ))
				return 0;
			//C0 = p*q
			TEV_alignColor( cur, p, q );
			TEV_setColor( cur, GX_CC_ZERO, TEVArgs[p].TEV_colorIn, TEVArgs[q].TEV_colorIn, GX_CC_ZERO,
				GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA || TEVArgs[q].KonstAAA, p, q );
			prod = cur++;
			return 2;
		}
		if (op[1].op == ADD)
		{
			int q = op[1].param1;
			if (!TEV_canFuse( false, p, q ))
				return 0;
			//C0 = q + p
			TEV_alignColor( cur, p, q );
			TEV_setColor( cur, TEVArgs[p].TEV_colorIn, GX_CC_ZERO, GX_CC_ZERO, TEVArgs[q].TEV_colorIn,
				GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA || TEVArgs[q].KonstAAA, p, q );
			prod = cur++;
			return 2;
		}
		return 0;
	}

	if ((j > 0) && (op[0].op == MUL) && (op[1].op == ADD))
	{
		int p = op[0].param1, q = op[1].param1;
		if (!TEV_canFuse( false, p, q ))
			return 0;
		//C0 = q + C0*p
		TEV_clampColor( prod );
		TEV_alignColor( cur, p, q );
		TEV_setColor( cur, GX_CC_ZERO, GX_CC_C0, TEVArgs[p].TEV_colorIn, TEVArgs[q].TEV_colorIn,
			GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA || TEVArgs[q].KonstAAA, p, q );
		prod = cur++;
		return 2;
	}
	return 0;
}

// One combiner cycle of alpha, from stage cur on. prod is the stage that last
//   wrote A0 (the running value), clamped when A0 is read as a, b or c: the
//   TEV takes only the low 8 bits there. exact: (A - B)*C + D as
//   A*C - B*C + D, which keeps a negative A - B; it takes another stage.
//   colorReadsAPREV: this cycle's color reads the previous alpha cycle
static void TEV_compileAlpha( CombinerStage *st, u8 &cur, u8 &prod, bool exact, bool colorReadsAPREV )
{
	for (int j = 0; j < st->numOps; j++)
	{
		CombinerOp *op = &st->op[j];

		int fused = TEV_fuseAlpha( st, j, cur, prod, exact );
		if (fused)
			j += fused - 1;
		// Bounds first: op[j+1] and op[j+2] must exist
		else if (exact && ((st->numOps - j) >= 3) &&
		    (op[0].op == SUB) && (op[1].op == MUL) && (op[2].op == ADD))
		{
			int B = op[0].param1, C = op[1].param1, D = op[2].param1;
			// The multiplier can go to APREV (free until the cycle's end) when
			//   nothing still to come in either channel reads APREV
			bool canSpill = !colorReadsAPREV && !TEV_opsRead( st, j, COMBINED, COMBINED_ALPHA );

			if (B == ONE)
			{
				// (A - 1)*C + D = D - (1 - A)*C
				TEV_clampAlpha( prod );
				if (TEV_stageTex( C, D ) == TEV_TEXCONFLICT && canSpill)
				{
					TEV_setAlpha( cur++, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, TEVArgs[C].TEV_alphaIn, GX_TEV_ADD, GX_TEVPREV, C );
					TEV_setAlpha( cur, GX_CA_APREV, GX_CA_ZERO, GX_CA_A0, TEVArgs[D].TEV_alphaIn, GX_TEV_SUB, GX_TEVREG0, D );
				}
				else
					TEV_setAlpha( cur, TEVArgs[C].TEV_alphaIn, GX_CA_ZERO, GX_CA_A0, TEVArgs[D].TEV_alphaIn, GX_TEV_SUB, GX_TEVREG0, C, D );
				prod = cur++;
			}
			else
			{
				TEV_clampAlpha( prod );
				if ((TEV_stageTex( C, D ) == TEV_TEXCONFLICT || TEV_stageTex( B, C ) == TEV_TEXCONFLICT) && canSpill)
				{
					// C (a texture) to APREV, so each stage samples one texture
					TEV_setAlpha( cur++, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, TEVArgs[C].TEV_alphaIn, GX_TEV_ADD, GX_TEVPREV, C );
					//A0 = D + A*C
					TEV_setAlpha( cur, GX_CA_ZERO, GX_CA_A0, GX_CA_APREV, TEVArgs[D].TEV_alphaIn, GX_TEV_ADD, GX_TEVREG0, D );
					prod = cur++;
					//A0 = A0 - B*C
					TEV_setAlpha( cur, GX_CA_ZERO, TEVArgs[B].TEV_alphaIn, GX_CA_APREV, GX_CA_A0, GX_TEV_SUB, GX_TEVREG0, B );
					prod = cur++;
				}
				else
				{
					//A0 = D + A*C
					TEV_setAlpha( cur, GX_CA_ZERO, GX_CA_A0, TEVArgs[C].TEV_alphaIn, TEVArgs[D].TEV_alphaIn, GX_TEV_ADD, GX_TEVREG0, C, D );
					prod = cur++;
					//A0 = A0 - B*C
					TEV_setAlpha( cur, GX_CA_ZERO, TEVArgs[B].TEV_alphaIn, TEVArgs[C].TEV_alphaIn, GX_CA_A0, GX_TEV_SUB, GX_TEVREG0, B, C );
					prod = cur++;
				}
			}
			j += 2;
		}
		else
		{
			int p = op->param1;
			switch (op->op)
			{
				case LOAD:
					//A0 = p
					TEV_setAlpha( cur, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, TEVArgs[p].TEV_alphaIn, GX_TEV_ADD, GX_TEVREG0, p );
					prod = cur++;
					break;
				case SUB:
					if ((j > 0) && (op[-1].op == LOAD) && (op[-1].param1 == ONE))
					{
						// 1 - p, in place of the load of one
						cur--;
						if (TEV_isConst( p ))
						{
							// The konst input can't be both 1 and p: p to A0 first
							TEV_setAlpha( cur, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, TEVArgs[p].TEV_alphaIn, GX_TEV_ADD, GX_TEVREG0, p );
							prod = cur++;
							TEV_clampAlpha( prod );
							TEV_setAlpha( cur, GX_CA_KONST, GX_CA_ZERO, GX_CA_A0, GX_CA_ZERO, GX_TEV_ADD, GX_TEVREG0, ONE );
						}
						else
							TEV_setAlpha( cur, GX_CA_KONST, GX_CA_ZERO, TEVArgs[p].TEV_alphaIn, GX_CA_ZERO, GX_TEV_ADD, GX_TEVREG0, ONE, p );
						prod = cur++;
					}
					else
					{
						//A0 = A0 - p
						TEV_setAlpha( cur, TEVArgs[p].TEV_alphaIn, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0, GX_TEV_SUB, GX_TEVREG0, p );
						prod = cur++;
					}
					break;
				case MUL:
					//A0 = A0 * p
					TEV_clampAlpha( prod );
					TEV_setAlpha( cur, GX_CA_ZERO, GX_CA_A0, TEVArgs[p].TEV_alphaIn, GX_CA_ZERO, GX_TEV_ADD, GX_TEVREG0, p );
					prod = cur++;
					break;
				case ADD:
					//A0 = A0 + p
					TEV_setAlpha( cur, TEVArgs[p].TEV_alphaIn, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0, GX_TEV_ADD, GX_TEVREG0, p );
					prod = cur++;
					break;
				case INTER:
				{
					// p1*p3 + p2*(1 - p3)
					int p1 = op->param1, p2 = op->param2, p3 = op->param3;
					u8 tex = TEV_stageTex( p1, p2, p3 );
					if (tex != TEV_TEXCONFLICT && TEV_stageKonst( true, p1, p2, p3 ) != TEV_KCONFLICT)
					{
						TEV_setAlpha( cur, TEVArgs[p2].TEV_alphaIn, TEVArgs[p1].TEV_alphaIn, TEVArgs[p3].TEV_alphaIn, GX_CA_ZERO,
							GX_TEV_ADD, GX_TEVREG0, p1, p2, p3 );
						prod = cur++;
						break;
					}
					if (tex == TEV_TEXCONFLICT && j == 0)
					{
						// Both textures: one arg to A0 first (free, as INTER
						//   is the first op), the other two in the next stage
						int q[3] = { p1, p2, p3 };
						int s;
						for (s = 0; s < 3; s++)
						{
							int o1 = q[(s+1)%3], o2 = q[(s+2)%3];
							if (TEV_stageTex( o1, o2 ) != TEV_TEXCONFLICT &&
							    TEV_stageKonst( true, o1, o2 ) != TEV_KCONFLICT)
								break;
						}
						if (s < 3)
						{
							u8 in[3];
							for (int k = 0; k < 3; k++)
								in[k] = (k == s) ? (u8)GX_CA_A0 : TEVArgs[q[k]].TEV_alphaIn;
							TEV_setAlpha( cur, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, TEVArgs[q[s]].TEV_alphaIn, GX_TEV_ADD, GX_TEVREG0, q[s] );
							prod = cur++;
							TEV_clampAlpha( prod );
							TEV_setAlpha( cur, in[1], in[0], in[2], GX_CA_ZERO, GX_TEV_ADD, GX_TEVREG0,
								q[(s+1)%3], q[(s+2)%3] );
							prod = cur++;
							break;
						}
					}
					//A0 = p2*(1 - p3)
					TEV_setAlpha( cur, TEVArgs[p2].TEV_alphaIn, GX_CA_ZERO, TEVArgs[p3].TEV_alphaIn, GX_CA_ZERO,
						GX_TEV_ADD, GX_TEVREG0, p2, p3 );
					prod = cur++;
					//A0 = A0 + p1*p3
					TEV_setAlpha( cur, GX_CA_ZERO, TEVArgs[p1].TEV_alphaIn, TEVArgs[p3].TEV_alphaIn, GX_CA_A0,
						GX_TEV_ADD, GX_TEVREG0, p1, p3 );
					prod = cur++;
					break;
				}
			}
		}

		if (j >= st->numOps - 1 && cur > 0 && prod < TEV_BUILD_STAGES)
		{
			// End of the cycle: its result to APREV
			TEVb.TEVstage[prod].alphaClamp = GX_ENABLE;
			TEVb.TEVstage[prod].alphaTevRegOut = GX_TEVPREV;
		}
	}
}

// One combiner cycle of color: as TEV_compileAlpha
static void TEV_compileColor( CombinerStage *st, u8 &cur, u8 &prod, bool exact )
{
	for (int j = 0; j < st->numOps; j++)
	{
		CombinerOp *op = &st->op[j];

		int fused = TEV_fuseColor( st, j, cur, prod, exact );
		if (fused)
			j += fused - 1;
		else if (exact && ((st->numOps - j) >= 3) &&
		    (op[0].op == SUB) && (op[1].op == MUL) && (op[2].op == ADD))
		{
			int B = op[0].param1, C = op[1].param1, D = op[2].param1;

			// The producer of C0, before any skip stage is inserted
			TEV_clampColor( prod );
			if ((B == K4) && (C == K5))
			{
				//C0 = D + A*K5
				TEV_alignColor( cur, C, D );
				TEV_setColor( cur, GX_CC_ZERO, GX_CC_C0, TEVArgs[C].TEV_colorIn, TEVArgs[D].TEV_colorIn,
					GX_TEV_ADD, GX_TEVREG0, TEVArgs[C].KonstAAA || TEVArgs[D].KonstAAA, C, D );
				prod = cur++;
				//C0 = C0 - K4*K5 (K5's konst alpha holds K4*K5)
				TEV_setColor( cur, TEVArgs[C].TEV_colorIn, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0,
					GX_TEV_SUB, GX_TEVREG0, TRUE, C );
				prod = cur++;
			}
			else if ((TEV_stageTex( C, D ) == TEV_TEXCONFLICT || TEV_stageTex( B, C ) == TEV_TEXCONFLICT) &&
			         !TEV_opsRead( st, j, COMBINED, COMBINED ))
			{
				// C (a texture) to CPREV, free until the cycle's end
				TEV_alignColor( cur, C );
				TEV_setColor( cur++, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, TEVArgs[C].TEV_colorIn,
					GX_TEV_ADD, GX_TEVPREV, TEVArgs[C].KonstAAA, C );
				//C0 = D + A*C
				TEV_alignColor( cur, D );
				TEV_setColor( cur, GX_CC_ZERO, GX_CC_C0, GX_CC_CPREV, TEVArgs[D].TEV_colorIn,
					GX_TEV_ADD, GX_TEVREG0, TEVArgs[D].KonstAAA, D );
				prod = cur++;
				//C0 = C0 - B*C
				TEV_alignColor( cur, B );
				TEV_setColor( cur, GX_CC_ZERO, TEVArgs[B].TEV_colorIn, GX_CC_CPREV, GX_CC_C0,
					GX_TEV_SUB, GX_TEVREG0, TEVArgs[B].KonstAAA, B );
				prod = cur++;
			}
			else
			{
				//C0 = D + A*C
				TEV_alignColor( cur, C, D );
				TEV_setColor( cur, GX_CC_ZERO, GX_CC_C0, TEVArgs[C].TEV_colorIn, TEVArgs[D].TEV_colorIn,
					GX_TEV_ADD, GX_TEVREG0, TEVArgs[C].KonstAAA || TEVArgs[D].KonstAAA, C, D );
				prod = cur++;
				//C0 = C0 - B*C
				TEV_alignColor( cur, B, C );
				TEV_setColor( cur, GX_CC_ZERO, TEVArgs[B].TEV_colorIn, TEVArgs[C].TEV_colorIn, GX_CC_C0,
					GX_TEV_SUB, GX_TEVREG0, TEVArgs[B].KonstAAA || TEVArgs[C].KonstAAA, B, C );
				prod = cur++;
			}
			j += 2;
		}
		else
		{
			int p = op->param1;
			switch (op->op)
			{
				case LOAD:
					TEV_alignColor( cur, p );
					TEV_setColor( cur, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, TEVArgs[p].TEV_colorIn,
						GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA, p );
					prod = cur++;
					break;
				case SUB:
					if ((j > 0) && (op[-1].op == LOAD) && (op[-1].param1 == ONE))
					{
						//C0 = 1 - p, in place of the load of one
						cur--;
						TEV_alignColor( cur, p );
						TEV_setColor( cur, GX_CC_ONE, GX_CC_ZERO, TEVArgs[p].TEV_colorIn, GX_CC_ZERO,
							GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA, p );
					}
					else
					{
						TEV_alignColor( cur, p );
						TEV_setColor( cur, TEVArgs[p].TEV_colorIn, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0,
							GX_TEV_SUB, GX_TEVREG0, TEVArgs[p].KonstAAA, p );
					}
					prod = cur++;
					break;
				case MUL:
					// The producer of C0, before any skip stage is inserted
					TEV_clampColor( prod );
					TEV_alignColor( cur, p );
					TEV_setColor( cur, GX_CC_ZERO, GX_CC_C0, TEVArgs[p].TEV_colorIn, GX_CC_ZERO,
						GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA, p );
					prod = cur++;
					break;
				case ADD:
					TEV_alignColor( cur, p );
					TEV_setColor( cur, TEVArgs[p].TEV_colorIn, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0,
						GX_TEV_ADD, GX_TEVREG0, TEVArgs[p].KonstAAA, p );
					prod = cur++;
					break;
				case INTER:
				{
					int p1 = op->param1, p2 = op->param2, p3 = op->param3;
					bool aaa = TEVArgs[p1].KonstAAA || TEVArgs[p2].KonstAAA || TEVArgs[p3].KonstAAA;
					u8 tex = TEV_stageTex( p1, p2, p3 );
					if (tex != TEV_TEXCONFLICT && TEV_stageKonst( false, p1, p2, p3 ) != TEV_KCONFLICT)
					{
						TEV_alignColor( cur, p1, p2, p3 );
						TEV_setColor( cur, TEVArgs[p2].TEV_colorIn, TEVArgs[p1].TEV_colorIn, TEVArgs[p3].TEV_colorIn, GX_CC_ZERO,
							GX_TEV_ADD, GX_TEVREG0, aaa, p1, p2, p3 );
						prod = cur++;
						break;
					}
					if (tex == TEV_TEXCONFLICT && j == 0)
					{
						// Both textures: one arg to C0 first (free, as INTER
						//   is the first op), the other two in the next stage
						int q[3] = { p1, p2, p3 };
						int s;
						for (s = 0; s < 3; s++)
						{
							int o1 = q[(s+1)%3], o2 = q[(s+2)%3];
							if (TEV_stageTex( o1, o2 ) != TEV_TEXCONFLICT &&
							    TEV_stageKonst( false, o1, o2 ) != TEV_KCONFLICT)
								break;
						}
						if (s < 3)
						{
							u8 in[3];
							for (int k = 0; k < 3; k++)
								in[k] = (k == s) ? (u8)GX_CC_C0 : TEVArgs[q[k]].TEV_colorIn;
							TEV_alignColor( cur, q[s] );
							TEV_setColor( cur, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, TEVArgs[q[s]].TEV_colorIn,
								GX_TEV_ADD, GX_TEVREG0, TEVArgs[q[s]].KonstAAA, q[s] );
							prod = cur++;
							TEV_clampColor( prod );
							TEV_alignColor( cur, q[(s+1)%3], q[(s+2)%3] );
							TEV_setColor( cur, in[1], in[0], in[2], GX_CC_ZERO, GX_TEV_ADD, GX_TEVREG0, aaa,
								q[(s+1)%3], q[(s+2)%3] );
							prod = cur++;
							break;
						}
					}
					//C0 = p2*(1 - p3)
					TEV_alignColor( cur, p2, p3 );
					TEV_setColor( cur, TEVArgs[p2].TEV_colorIn, GX_CC_ZERO, TEVArgs[p3].TEV_colorIn, GX_CC_ZERO,
						GX_TEV_ADD, GX_TEVREG0, TEVArgs[p2].KonstAAA || TEVArgs[p3].KonstAAA, p2, p3 );
					prod = cur++;
					//C0 = C0 + p1*p3
					TEV_alignColor( cur, p1, p3 );
					TEV_setColor( cur, GX_CC_ZERO, TEVArgs[p1].TEV_colorIn, TEVArgs[p3].TEV_colorIn, GX_CC_C0,
						GX_TEV_ADD, GX_TEVREG0, TEVArgs[p1].KonstAAA || TEVArgs[p3].KonstAAA, p1, p3 );
					prod = cur++;
					break;
				}
			}
		}

		if (j >= st->numOps - 1 && cur > 0 && prod < TEV_BUILD_STAGES)
		{
			// End of the cycle: its result to CPREV
			TEVb.TEVstage[prod].colorClamp = GX_ENABLE;
			TEVb.TEVstage[prod].colorTevRegOut = GX_TEVPREV;
		}
	}
}

// Compile into TEVb; returns the number of stages
static u8 TEV_compile( Combiner *color, Combiner *alpha, bool exact )
{
	for (int i = 0; i < TEV_MAX_CONST; i++)
		TEVb.TEVconstant[i] = NULL_CONST_REG;
	TEVb.numConst = 0;
	TEVb.overflow = false;

	for (int i = 0; i < TEV_BUILD_STAGES; i++)
	{
		TEVb.TEVstage[i].texmap = GX_TEXMAP_NULL;
		TEVb.TEVstage[i].texcoord = GX_TEXCOORDNULL;
		TEVb.TEVstage[i].color = GX_COLOR0A0;
		TEVb.TEVstage[i].colorClamp = GX_DISABLE;
		TEVb.TEVstage[i].alphaClamp = GX_DISABLE;
	}

	int rounds = max( color->numStages, alpha->numStages );
	u8 curA = 0, curC = 0, prodA = 0, prodC = 0;

	for (int r = 0; r < rounds && !TEVb.overflow; r++)
	{
		// A channel merged into one cycle goes in the last: its color can
		//   read the other channel's first cycle
		int ia = r - (rounds - alpha->numStages);
		int ic = r - (rounds - color->numStages);
		bool colorReadsAPREV = (ic >= 0) && TEV_opsRead( &color->stage[ic], 0, COMBINED_ALPHA, COMBINED_ALPHA );

		if (ia >= 0)
			TEV_compileAlpha( &alpha->stage[ia], curA, prodA, exact, colorReadsAPREV );
		if (ic >= 0)
			TEV_compileColor( &color->stage[ic], curC, prodC, exact );

		if (colorReadsAPREV && (ia >= 0) && (curA < curC) && (prodA < TEV_BUILD_STAGES))
		{
			// This cycle's color still reads the previous alpha cycle after
			//   this alpha cycle ends: hold its result in A0 until then
			TEVb.TEVstage[prodA].alphaTevRegOut = GX_TEVREG0;
			while (curA < curC - 1)
				TEV_skipAlpha( curA++ );
			TEV_setAlpha( curA, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0, GX_TEV_ADD, GX_TEVPREV );
			TEV_clampAlpha( curA );
			prodA = curA++;
		}

		// Both channels end the cycle in the same stage, so the next cycle
		//   reads both cycles' results (CPREV, APREV)
		while (curA < curC)
			TEV_skipAlpha( curA++ );
		while (curC < curA)
			TEV_skipColor( curC++ );
	}

	if (TEVb.overflow || curA == 0)
		return 0xFF;

	TEV_clampColor( curC - 1 );	//Clamp the last TEV stage
	TEV_clampAlpha( curA - 1 );
	return curA;
}

// The last resort, for a combiner too big for the TEV: the shade color
static u8 TEV_compileFallback()
{
	for (int i = 0; i < TEV_MAX_CONST; i++)
		TEVb.TEVconstant[i] = NULL_CONST_REG;
	TEVb.numConst = 0;
	TEVb.overflow = false;

	TEVCombinerStage *s = &TEVb.TEVstage[0];
	s->texmap = GX_TEXMAP_NULL;
	s->texcoord = GX_TEXCOORDNULL;
	TEV_setColor( 0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC, GX_TEV_ADD, GX_TEVPREV, false );
	TEV_setAlpha( 0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA, GX_TEV_ADD, GX_TEVPREV );
	s->colorClamp = GX_ENABLE;
	s->alphaClamp = GX_ENABLE;
	return 1;
}

static void TEV_initNoise();

void Init_TEV_combine()	//Called at Combiner Init
{
	//Load dummy tex for first 2 textures. Maybe should for 2 more for Noise/FB textures.
	TextureCache_ActivateDummy( 0 );
	TextureCache_ActivateDummy( 1 );
	TextureCache_ActivateDummy( 2 );
	TEV_initNoise();

	/*
	if ((OGL.ARB_texture_env_crossbar) || (OGL.NV_texture_env_combine4) || (OGL.ATIX_texture_env_route))
	{
		TexEnvArgs[TEXEL0].source = GL_TEXTURE0_ARB;
		TexEnvArgs[TEXEL0_ALPHA].source = GL_TEXTURE0_ARB;

		TexEnvArgs[TEXEL1].source = GL_TEXTURE1_ARB;
		TexEnvArgs[TEXEL1_ALPHA].source = GL_TEXTURE1_ARB;
	}

	if (OGL.ATI_texture_env_combine3)
	{
		TexEnvArgs[ONE].source = GL_ONE;
		TexEnvArgs[ZERO].source = GL_ZERO;
	}*/
}

void Uninit_TEV_combine()	//Never Called...
{
/*	for (int i = 0; i < OGL.maxTextureUnits; i++)
	{
		glActiveTextureARB( GL_TEXTURE0_ARB + i );
		glTexEnvi( GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE );
	}*/
}

// The colors last written to TEVREG1, TEVREG2 and KCOLOR0..3, so that only
//   changed ones are written again (invalid after Reset_TEV_combine)
static u32 TEVcolorShadow[6];
static bool TEVcolorShadowValid[6];

static inline bool TEV_colorChanged( int slot, GXColor c )
{
	u32 v = ((u32)c.r << 24) | ((u32)c.g << 16) | ((u32)c.b << 8) | c.a;
	if (TEVcolorShadowValid[slot] && (TEVcolorShadow[slot] == v))
		return false;
	TEVcolorShadow[slot] = v;
	TEVcolorShadowValid[slot] = true;
	return true;
}

void Update_TEV_combine_Colors( TEVCombiner *TEVcombiner )	//Called from OGL_UpdateStates()
{
	//Set Constant TEV registers
	GXColor GXconstantColor;

	GXconstantColor.r = GXcastf32u8(gDP.primColor.r);
	GXconstantColor.g = GXcastf32u8(gDP.primColor.g);
	GXconstantColor.b = GXcastf32u8(gDP.primColor.b);
	GXconstantColor.a = GXcastf32u8(gDP.primColor.a);
	if (TEV_colorChanged( 0, GXconstantColor ))
		GX_SetTevColor(GX_TEVREG1, GXconstantColor);

	GXconstantColor.r = GXcastf32u8(gDP.envColor.r);
	GXconstantColor.g = GXcastf32u8(gDP.envColor.g);
	GXconstantColor.b = GXcastf32u8(gDP.envColor.b);
	GXconstantColor.a = GXcastf32u8(gDP.envColor.a);
	if (TEV_colorChanged( 1, GXconstantColor ))
		GX_SetTevColor(GX_TEVREG2, GXconstantColor);

	for (int i = 0; i < TEV_MAX_CONST; i++)
	{
		if ( TEVcombiner->TEVconstant[i] != NULL_CONST_REG )
		{
			switch (i)
			{
			case TEV_CENTER:
				GXconstantColor.r = GXcastf32u8(gDP.key.center.r);
				GXconstantColor.g = GXcastf32u8(gDP.key.center.g);
				GXconstantColor.b = GXcastf32u8(gDP.key.center.b);
				GXconstantColor.a = GXcastf32u8(gDP.key.center.a);
				break;
			case TEV_SCALE:
				GXconstantColor.r = GXcastf32u8(gDP.key.scale.r);
				GXconstantColor.g = GXcastf32u8(gDP.key.scale.g);
				GXconstantColor.b = GXcastf32u8(gDP.key.scale.b);
				GXconstantColor.a = GXcastf32u8(gDP.key.scale.a);
				break;
			case TEV_PRIMLODFRAC:
				GXconstantColor.r =
				GXconstantColor.g =
				GXconstantColor.b =
				GXconstantColor.a = GXcastf32u8(gDP.primColor.l);
				break;
			case TEV_K4:
				GXconstantColor.r =
				GXconstantColor.g =
				GXconstantColor.b = gDP.convert.k4;
				GXconstantColor.a = (gDP.convert.k4 * gDP.convert.k5 + 0x80) >> 8;
				break;
			case TEV_K5:
				GXconstantColor.r =
				GXconstantColor.g =
				GXconstantColor.b = gDP.convert.k5;
				GXconstantColor.a = (gDP.convert.k5 * gDP.convert.k4 + 0x80) >> 8;
				break;
			}
			if (TEV_colorChanged( 2 + TEVcombiner->TEVconstant[i], GXconstantColor ))
				GX_SetTevKColor(TEVconstRegs[TEVcombiner->TEVconstant[i]].tev_regid, GXconstantColor);

#ifdef DBGCOMBINE
#ifdef GLN64_SDLOG
			sprintf(txtbuffer,"SetTEVConst: TEVinp %d, TEVind %d, TEVregID %d, GXcol %d,%d,%d,%d\n", i, TEVcombiner->TEVconstant[i], TEVconstRegs[TEVcombiner->TEVconstant[i]].tev_regid, GXconstantColor.r, GXconstantColor.g, GXconstantColor.b, GXconstantColor.a);
			DEBUG_print(txtbuffer,DBG_SDGECKOPRINT);
#endif // GLN64_SDLOG
#endif // DBGCOMBINE
		}
	}
}

TEVCombiner *Compile_TEV_combine( Combiner *color, Combiner *alpha )
{
	// The stage count must leave a stage for the Z texture. Without the
	//   exact (A - B)*C + D a combiner takes fewer stages
	u8 numStages = TEV_compile( color, alpha, true );
	if (numStages > TEV_MAX_STAGES - 1)
		numStages = TEV_compile( color, alpha, false );
	if (numStages > TEV_MAX_STAGES - 1)
		numStages = TEV_compileFallback();

	TEVCombiner *TEVcombiner = (TEVCombiner*)malloc( sizeof( TEVCombiner ) );
	if (!TEVcombiner)
	{
		printf("TEV combiner: out of memory\n");
		abort();
	}

	for (int i = 0; i < TEV_MAX_CONST; i++)
		TEVcombiner->TEVconstant[i] = TEVb.TEVconstant[i];
	TEVcombiner->numConst = TEVb.numConst;

	TEVcombiner->usesT0 = FALSE;
	TEVcombiner->usesT1 = FALSE;
	TEVcombiner->usesNoise = FALSE;
	for (int i = 0; i < numStages; i++)
	{
		TEVcombiner->TEVstage[i] = TEVb.TEVstage[i];
		// What the stages sample, so where an arg's texture was lost it isn't loaded
		TEVcombiner->usesT0 |= TEVb.TEVstage[i].texmap == GX_TEXMAP0;
		TEVcombiner->usesT1 |= TEVb.TEVstage[i].texmap == GX_TEXMAP1;
		TEVcombiner->usesNoise |= TEVb.TEVstage[i].texmap == GX_TEXMAP3;
	}

	// Store TEV Environment parameters
	TEVcombiner->numTexGens = TEVcombiner->usesT1 ? 2 : (TEVcombiner->usesT0 ? 1 : 0);	// T1 is TEXCOORD1
	TEVcombiner->numColChans = 1;	//input for GX_SetNumChans(u8 num)
	TEVcombiner->numTevStages = numStages;	//input for GX_SetNumTevStages(u8 num)

#if 0 //def DBGCOMBINE
	sprintf(txtbuffer,"TEV:%d stages, %d tex, %d chans", TEVcombiner->numTevStages, TEVcombiner->numTexGens, TEVcombiner->numColChans);
	DEBUG_print(txtbuffer,18);
#endif

	return TEVcombiner;
}

void BeginTextureUpdate_TEV_combine()	//Called from OGL_UpdateStates() before loading new textures.
{
/*	for (int i = 0; i < OGL.maxTextureUnits; i++)
	{
		glActiveTextureARB( GL_TEXTURE0_ARB + i );
		glDisable( GL_TEXTURE_2D );
	}*/
}

void EndTextureUpdate_TEV_combine()	//Never called - Set_texture_env_combine() is called instead.
{
/*	for (int i = 0; i < ((TexEnvCombiner*)combiner.current->compiled)->usedUnits; i++)
	{
		glActiveTextureARB( GL_TEXTURE0_ARB + i );
		glEnable( GL_TEXTURE_2D );
	}*/
}

// The N64's NOISE input: random intensities, sampled per pixel
#define TEV_NOISE_SIZE 64
static GXTexObj TEVnoiseTex;
static u8 *TEVnoiseData = NULL;
static u32 TEVnoiseSeed = 0x2545F491;

static u32 TEV_random()
{
	// xorshift32
	TEVnoiseSeed ^= TEVnoiseSeed << 13;
	TEVnoiseSeed ^= TEVnoiseSeed >> 17;
	TEVnoiseSeed ^= TEVnoiseSeed << 5;
	return TEVnoiseSeed;
}

static void TEV_initNoise()
{
	if (TEVnoiseData) return;
	TEVnoiseData = (u8*)memalign( 32, TEV_NOISE_SIZE * TEV_NOISE_SIZE );
	if (!TEVnoiseData) return;
	for (int i = 0; i < TEV_NOISE_SIZE * TEV_NOISE_SIZE; i++)
		TEVnoiseData[i] = (u8)(TEV_random() >> 24);
	DCFlushRange( TEVnoiseData, TEV_NOISE_SIZE * TEV_NOISE_SIZE );
	GX_InitTexObj( &TEVnoiseTex, TEVnoiseData, TEV_NOISE_SIZE, TEV_NOISE_SIZE, GX_TF_I8, GX_REPEAT, GX_REPEAT, GX_FALSE );
	GX_InitTexObjLOD( &TEVnoiseTex, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_DISABLE, GX_DISABLE, GX_ANISO_1 );
}

// NOISE samples TEXMAP3 through TEXCOORD3, generated from the position at
//   about a texel per pixel, at a random offset each time
static void TEV_loadNoise()
{
	Mtx m;
	if (!TEVnoiseData) return;
	GX_LoadTexObj( &TEVnoiseTex, GX_TEXMAP3 );
	guMtxIdentity( m );
	m[0][0] = 320.0f / TEV_NOISE_SIZE;
	m[1][1] = 240.0f / TEV_NOISE_SIZE;
	m[0][3] = (f32)(TEV_random() & 0xFFFF) / 65536.0f;
	m[1][3] = (f32)(TEV_random() & 0xFFFF) / 65536.0f;
	GX_LoadTexMtxImm( m, GX_TEXMTX1, GX_MTX2x4 );
	GX_SetTexCoordGen( GX_TEXCOORD3, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX1 );
}

// Whether the bound combiner has the Z texture stage (-1: none bound)
static int TEVztexStage = -1;

void Set_TEV_combine( TEVCombiner *TEVcombiner )	//Called from OGL_UpdateStates() after loading new textures.
{													//Also called from OGL_UpdateStates() when combiner changed.  2x necessary???
	combiner.usesT0 = TEVcombiner->usesT0;
	combiner.usesT1 = TEVcombiner->usesT1;
	combiner.usesNoise = TEVcombiner->usesNoise;

	combiner.vertex.color = SHADE;
	combiner.vertex.secondaryColor = SHADE;
	combiner.vertex.alpha = SHADE_ALPHA;

	// A last stage for the Z texture only when it's on (primitive depth): it
	//   samples TEXMAP2 through TEXCOORD2, so that must be generated
	bool ztex = (gDP.otherMode.depthSource == G_ZS_PRIM);
	u32 numTexGens = TEVcombiner->numTexGens;
	if (ztex) numTexGens = 3;
	if (TEVcombiner->usesNoise)
	{
		numTexGens = 4;
		TEV_loadNoise();
	}

	//Set TEV environment variables
	GX_SetNumChans(TEVcombiner->numColChans);
	GX_SetNumTexGens(numTexGens);
	GX_SetNumTevStages(TEVcombiner->numTevStages + (ztex ? 1 : 0));

#ifdef DBGCOMBINE
#ifdef GLN64_SDLOG
	sprintf(txtbuffer,"TEV:%d stages, %d tex, %d chans\n", TEVcombiner->numTevStages, TEVcombiner->numTexGens, TEVcombiner->numColChans);
//	DEBUG_print(txtbuffer,18);
	DEBUG_print(txtbuffer,DBG_SDGECKOPRINT);
#endif // GLN64_SDLOG
#endif // DBGCOMBINE

	//Set TEV stage variables
	for (u8 tevstage = 0; tevstage < TEVcombiner->numTevStages; tevstage++)
	{
		GX_SetTevOrder (tevstage, TEVcombiner->TEVstage[tevstage].texcoord, TEVcombiner->TEVstage[tevstage].texmap, TEVcombiner->TEVstage[tevstage].color);
		GX_SetTevColorIn (tevstage, TEVcombiner->TEVstage[tevstage].colorA, TEVcombiner->TEVstage[tevstage].colorB, TEVcombiner->TEVstage[tevstage].colorC, TEVcombiner->TEVstage[tevstage].colorD);
		GX_SetTevColorOp (tevstage, TEVcombiner->TEVstage[tevstage].colorTevop, GX_TB_ZERO, GX_CS_SCALE_1, TEVcombiner->TEVstage[tevstage].colorClamp, TEVcombiner->TEVstage[tevstage].colorTevRegOut);
		GX_SetTevKColorSel(tevstage, TEVcombiner->TEVstage[tevstage].tevKColSel);
		GX_SetTevAlphaIn (tevstage, TEVcombiner->TEVstage[tevstage].alphaA, TEVcombiner->TEVstage[tevstage].alphaB, TEVcombiner->TEVstage[tevstage].alphaC, TEVcombiner->TEVstage[tevstage].alphaD);
		GX_SetTevAlphaOp (tevstage, TEVcombiner->TEVstage[tevstage].alphaTevop, GX_TB_ZERO, GX_CS_SCALE_1, TEVcombiner->TEVstage[tevstage].alphaClamp, TEVcombiner->TEVstage[tevstage].alphaTevRegOut);
		GX_SetTevKAlphaSel(tevstage, TEVcombiner->TEVstage[tevstage].tevKAlphaSel);

#ifdef DBGCOMBINE
#ifdef GLN64_SDLOG
		sprintf(txtbuffer,"stage%d: tx %d, map %d, col %d; inCol %d, %d, %d, %d; ColorOp %d, ColorOut %d\n", tevstage, TEVcombiner->TEVstage[tevstage].texcoord, TEVcombiner->TEVstage[tevstage].texmap, TEVcombiner->TEVstage[tevstage].color, TEVcombiner->TEVstage[tevstage].colorA, TEVcombiner->TEVstage[tevstage].colorB, TEVcombiner->TEVstage[tevstage].colorC, TEVcombiner->TEVstage[tevstage].colorD, TEVcombiner->TEVstage[tevstage].colorTevop, TEVcombiner->TEVstage[tevstage].colorTevRegOut);
//		DEBUG_print(txtbuffer,19+2*tevstage);
		DEBUG_print(txtbuffer,DBG_SDGECKOPRINT);
		sprintf(txtbuffer," Kcol %d, Kalp %d;  inAlpha %d, %d, %d, %d; AlphaOp %d, AlphaOut %d\n", TEVcombiner->TEVstage[tevstage].tevKColSel, TEVcombiner->TEVstage[tevstage].tevKAlphaSel, TEVcombiner->TEVstage[tevstage].alphaA, TEVcombiner->TEVstage[tevstage].alphaB, TEVcombiner->TEVstage[tevstage].alphaC, TEVcombiner->TEVstage[tevstage].alphaD, TEVcombiner->TEVstage[tevstage].alphaTevop, TEVcombiner->TEVstage[tevstage].alphaTevRegOut);
//		DEBUG_print(txtbuffer,20+2*tevstage);
		DEBUG_print(txtbuffer,DBG_SDGECKOPRINT);
#endif // GLN64_SDLOG
#endif // DBGCOMBINE
	}
	if (ztex)
	{
		//Configure final stage for Ztexture
		GX_SetTevOp ((u8) TEVcombiner->numTevStages, GX_PASSCLR);
		GX_SetTevOrder ((u8) TEVcombiner->numTevStages, GX_TEXCOORD2, GX_TEXMAP2, GX_COLORNULL);
	}
	TEVztexStage = ztex;
}

// The depth source changed: add or remove the Z texture stage
void Update_TEV_combine_Ztex()
{
	int ztex = (gDP.otherMode.depthSource == G_ZS_PRIM);
	if (combiner.current && (TEVztexStage != -1) && (ztex != TEVztexStage))
		Set_TEV_combine( (TEVCombiner*)combiner.current->compiled );
}

// GX state was changed outside the combiner (menu, OSD): bind it again
void Reset_TEV_combine()
{
	TEVztexStage = -1;
	for (int i = 0; i < 6; i++)
		TEVcolorShadowValid[i] = false;
}

// ****************************
// TEV Debugging Code
/*	if (combiner.current->combine.muxs1 == 0x350ce37f || combiner.current->combine.muxs1 == 0x00272c60)
	{
		sprintf(txtbuffer,"Combiner: usesT1 = %d, OGL.ARB_multi = %d; GXtex1 = %x", combiner.usesT1, OGL.ARB_multitexture,(u32)cache.current[1]->GXtexture);
		DEBUG_print(txtbuffer,15);
		sprintf(txtbuffer,"Combiner: mux0 = %x, mux1 = %x", combiner.current->combine.muxs0, combiner.current->combine.muxs1);
		DEBUG_print(txtbuffer,16);
		TEVCombiner* TEVcombiner = (TEVCombiner*)combiner.current->compiled;
		sprintf(txtbuffer,"TEV:%d stages, %d tex, %d chans, %d constCols", TEVcombiner->numTevStages, TEVcombiner->numTexGens, TEVcombiner->numColChans, TEVcombiner->numConst);
		DEBUG_print(txtbuffer,17);
		sprintf(txtbuffer,"const Cols: %d, %d, %d, %d, %d, %d, %d, %d", TEVcombiner->TEVconstant[0], TEVcombiner->TEVconstant[1], TEVcombiner->TEVconstant[2], TEVcombiner->TEVconstant[3], TEVcombiner->TEVconstant[4], TEVcombiner->TEVconstant[5], TEVcombiner->TEVconstant[6], TEVcombiner->TEVconstant[7]);
		DEBUG_print(txtbuffer,18);

		for (u8 tevstage = 0; tevstage < TEVcombiner->numTevStages; tevstage++)
		{
			sprintf(txtbuffer,"stage%d: tx %d, map %d, col %d; inCol %d, %d, %d, %d; ColorClamp %d, ColorOp %d, ColorOut %d", tevstage, TEVcombiner->TEVstage[tevstage].texcoord, TEVcombiner->TEVstage[tevstage].texmap, TEVcombiner->TEVstage[tevstage].color, TEVcombiner->TEVstage[tevstage].colorA, TEVcombiner->TEVstage[tevstage].colorB, TEVcombiner->TEVstage[tevstage].colorC, TEVcombiner->TEVstage[tevstage].colorD, TEVcombiner->TEVstage[tevstage].colorClamp, TEVcombiner->TEVstage[tevstage].colorTevop, TEVcombiner->TEVstage[tevstage].colorTevRegOut);
			DEBUG_print(txtbuffer,19+2*tevstage);
			sprintf(txtbuffer," Kcol %d, Kalp %d;  inAlpha %d, %d, %d, %d; AlphaClamp %d, AlphaOp %d, AlphaOut %d", TEVcombiner->TEVstage[tevstage].tevKColSel, TEVcombiner->TEVstage[tevstage].tevKAlphaSel, TEVcombiner->TEVstage[tevstage].alphaA, TEVcombiner->TEVstage[tevstage].alphaB, TEVcombiner->TEVstage[tevstage].alphaC, TEVcombiner->TEVstage[tevstage].alphaD, TEVcombiner->TEVstage[tevstage].alphaClamp, TEVcombiner->TEVstage[tevstage].alphaTevop, TEVcombiner->TEVstage[tevstage].alphaTevRegOut);
			DEBUG_print(txtbuffer,20+2*tevstage);
		}
	}*/
// ****************************

