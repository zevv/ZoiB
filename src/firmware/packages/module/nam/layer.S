/* A2-Lite kernels. One layer is three passes over 64 samples:
 *
 *   pair   channels 0 and 1: each MAC instruction multiplies one input
 *          lane by the weights of both channels (A0 and A1)
 *   mono   channel 2: two lanes for each MAC instruction
 *   mix    the three residual rows; writes the next layer's input
 *
 * Old taps come from the packed window: six bytes for each frame, so a
 * frame starts on a word (E: words (h0,h1) (h2,x)) or two bytes after
 * one (O: words (x,h0) (h1,h2)). Dilations are odd: the layouts
 * alternate from tap to tap and from sample to sample. Each loop body
 * is one even and one odd sample. The newest tap comes from cur.
 *
 * Coefficients come from the model's cooked streams in the order of use,
 * through the data cache. Each instruction reads at most one coefficient
 * word and one L1 data word. Two L1 accesses in one instruction cost a
 * cycle if they share a 4 KiB sub-bank and address bit 2; cache and
 * SRAM never do. No L register changes. */
#include "../../../../shared/znam_l1.h"

.text

/* nam_copy(dst, src, words). The store of word i and the load of a later
 * word share an instruction. Select the load whose address differs from
 * the store in bit 2: no sub-bank collision. Reads two words past src. */
.align 4
.global _nam_copy
_nam_copy:
    CC = R2 <= 0;
    IF CC JUMP 9f;
    I0 = R1; I1 = R0;
    R3 = R0 ^ R1;
    P1 = R2;
    CC = BITTST(R3, 2);
    R0 = [I0++];
    IF CC JUMP 2f;
    LSETUP (1f, 1f) LC0 = P1;
1:  MNOP || [I1++] = R0 || R0 = [I0++];
    RTS;
2:  R1 = [I0++];
    P1 = P1 >> 1;
    CC = P1 == 0;
    IF CC JUMP 4f;
    LSETUP (3f, 5f) LC0 = P1;
3:  MNOP || [I1++] = R0 || R0 = [I0++];
5:  MNOP || [I1++] = R1 || R1 = [I0++];
4:  CC = BITTST(R2, 0);
    IF !CC JUMP 9f;
    [I1++] = R0;
9:  RTS;

/* nam_expand(work, in, initial): Q31 input to the dry lane and three scaled
 * residuals, as frames in cur and as the packed current block. Biased
 * rounding matches (v + half) >> shift in the C oracle. */
.align 4
.global _nam_expand
_nam_expand:
    [--SP] = (R7:4, P5:3);
    P5 = R0; P1 = R1; P2 = R2;
    R4 = ASTAT; [--SP] = R4; BITSET(R4,8); ASTAT = R4;
    R0 = [P2++]; R1 = [P2++]; R3 = [P2];
    R1 = PACK(R1.L,R0.L);
    P0 = NAM_CUR; P0 = P5 + P0;
    R0 = P5; R2 = NAM_DRY (X); R2 = R0 + R2; I2 = R2;
    R2 = NAM_WCUR (X); R2 = R0 + R2; I3 = R2;
    P2 = 32;
    LSETUP (1f, 2f) LC0 = P2;
1:  R0 = [P1++];
    R0.L = R0 (RND);
    R2.H = R0.L * R1.H, R2.L = R0.L * R1.L || W[I2++] = R0.L;
    R0.H = R0.L << 0 || [P0++] = R2;
    R0.L = R0.L * R3.L || [I3++] = R2;
    R4 = [P1++];
    R4.L = R4 (RND) || [P0++] = R0;
    R5.H = R4.L * R1.H, R5.L = R4.L * R1.L || W[I3++] = R0.L;
    R4.H = R4.L << 0 || W[I2++] = R4.L;
    R4.L = R4.L * R3.L || [P0++] = R5;
    W[I3++] = R5.L;
    W[I3++] = R5.H;
    W[I3++] = R4.L;
2:  [P0++] = R4;
    R4 = [SP++]; ASTAT = R4;
    (R7:4, P5:3) = [SP++];
    RTS;

/* ------------------------------------------------------------------ pair
 * Stream: three words (w0,w1) for each old tap, oldest first, one for each
 * lane; four for the newest tap (the last is the dry lane). Then:
 * shift0 | shift1,656 | pos0 | pos1 | neg0 | neg1 | 2^skip0,2^skip1.
 * x words alternate R0/R1, weights alternate R2/R3 for each step. */
.macro pm xr, xh, slot
  .if st == 0
    A1 = \xr\().\xh * R2.H, A0 = \xr\().\xh * R2.L (IS) || R3 = [I1++] \slot;
  .elseif st & 1
    A1 += \xr\().\xh * R3.H, A0 += \xr\().\xh * R3.L (IS) || R2 = [I1++] \slot;
  .else
    A1 += \xr\().\xh * R2.H, A0 += \xr\().\xh * R2.L (IS) || R3 = [I1++] \slot;
  .endif
  .set st, st+1
.endm

/* lay is the layout of the oldest tap: 0 = O, 1 = E. The last old tap
 * rewinds with M2 and loads the first word of the newest frame. */
.macro ptaps first, count
    .set lay, \first
    .set left, \count
  .rept \count
    .set left, left-1
    .if lay
        pm R0, L
      .if left
        pm R0, H, "|| R1 = [I0++M1]"
        pm R1, L, "|| R0 = [I0++]"
      .else
        pm R0, H, "|| R1 = [I0++M2]"
        pm R1, L, "|| R0 = [P0++]"
      .endif
    .else
      .if left
        pm R0, H, "|| R1 = [I0++M0]"
        pm R1, L
        pm R1, H, "|| R0 = [I0++]"
      .else
        pm R0, H, "|| R1 = [I0++M2]"
        pm R1, L
        pm R1, H, "|| R0 = [P0++]"
      .endif
    .endif
    .set lay, 1-lay
  .endr
.endm

.macro pnewest slot
    pm R0, L, "\slot"
    pm R0, H, "|| R1 = [P0++]"
    pm R1, L, "|| [P3++] = R4"
    pm R1, H
.endm

/* ca holds the first constant after the last MAC step, cb is the other
 * weight register. v is the Q12 dot; 16*v fits (fits_q12). The negative
 * branch is 656*(v >> 16) + 16*neg: 41*(z >> 12) + neg in Q8. */
.macro pact12 ca, cb, end
    A0 = ASHIFT A0 BY \ca\().L || \cb = [I1++];
    A1 = ASHIFT A1 BY \cb\().L || R4 = [I1++];
    R0 = A0, R1 = A1 || R5 = [I1++];
    R6.L = R0 + R4 (RND12) || R7 = [I1++];
    R6.H = R1 + R5 (RND12) || R4 = [I1++];
    R0 = R0.H * \cb\().H (IS);
    R1 = R1.H * \cb\().H (IS) || R5 = [I1++M3];
    \ca\().L = R0 + R7 (RND12) || R7 = [P3++];
    \ca\().H = R1 + R4 (RND12) || R4 = [P3--];
    R6 = MAX(R6, \ca) (V) || R0 = [I0++];
    R2 = R6.L * R5.L, R3 = R6.H * R5.H (IS) || [P2++] = R6;
    R7 = R7 + R2 (NS) || R2 = [I1++];
  .if \end
2:
  .endif
    R4 = R4 + R3 (NS) || [P3++] = R7;
.endm

/* Q8 fallback for rows outside fits_q12. z = sat(dot >> shift);
 * y = sat16(max(sat(z + pos + 128), 41*(z >> 12) + neg + 128) >> 8). */
.macro pact8 ca, cb, end
    A0 = ASHIFT A0 BY \ca\().L || \cb = [I1++];
    A1 = ASHIFT A1 BY \cb\().L || R4 = [I1++];
    R0 = A0, R1 = A1 || R5 = [I1++];
    R6 = R0 + R4 (S) || R7 = [I1++];
    R5 = R1 + R5 (S) || R4 = [I1++];
    R0 >>>= 12;
    R1 >>>= 12;
    R2 = 41 (X);
    R0 *= R2;
    R1 *= R2;
    R0 = R0 + R7;
    R1 = R1 + R4;
    R6 = MAX(R6, R0) || R2 = [I1++];
    R5 = MAX(R5, R1) || R3 = [I1++M3];
    R6 = R6 << 8 (S);
    R5 = R5 << 8 (S);
    R6 >>>= 16;
    R5 >>>= 16;
    R0 = PACK(R5.L, R6.L) || R7 = [P3++];
    R2 = ASHIFT R6 BY R2.L || R4 = [P3--];
    R3 = ASHIFT R5 BY R3.L || [P2++] = R0;
    R7 = R7 + R2 (NS) || R0 = [I0++];
  .if \end
2:
  .endif
    R4 = R4 + R3 (NS) || [P3++] = R7 || R2 = [I1++];
.endm

/* nam_pair*(work, geo, stream)
 * fix: the odd short sample ends on an E tap, four bytes further than the
 * even one. A dummy load steps back so that both use M2. */
.macro pairk name, first, count, act, ca, cb, len, fix
    .align 4
    .global _\name
_\name:
    [--SP] = (R7:4, P5:3);
    P5 = R0; P1 = R1; I1 = R2;
    R3 = NAM_WCUR (X); R0 = R0 + R3;
    R3 = [P1++]; R0 = R0 - R3; I0 = R0;
    R3 = [P1++]; M0 = R3;
    R3 = [P1++]; M1 = R3;
    R3 = [P1++]; M2 = R3;
    R3 = -(4*\len-4) (X); M3 = R3;
    P0 = NAM_CUR; P0 = P5 + P0;
    P3 = NAM_SKAB-4; P3 = P5 + P3;
    P2 = NAM_AOUT; P2 = P5 + P2;
    R4 = [P3];
    R0 = [I0++]; R2 = [I1++];
    P1 = 32;
    LSETUP (1f, 2f) LC0 = P1;
1:
    .set st, 0
    ptaps \first, \count
    pnewest
    \act \ca, \cb, 0
    .set st, 0
    ptaps 1-\first, \count
  .if \fix
    pnewest "|| R5 = [I0--]"
  .else
    pnewest
  .endif
    \act \ca, \cb, 1
    [P3++] = R4;
    (R7:4, P5:3) = [SP++];
    RTS;
.endm

/* Short: 19 steps, the last uses R2 and loads R3. Long: 46 steps. */
pairk nam_pair6,   0, 5,  pact12, R3, R2, 26, 1
pairk nam_pair6s,  0, 5,  pact8,  R3, R2, 27, 1
pairk nam_pair15,  1, 14, pact12, R2, R3, 53, 0
pairk nam_pair15s, 1, 14, pact8,  R2, R3, 54, 0

/* ------------------------------------------------------------------ mono
 * Stream: (w0,w1) (w2,dry) for the newest tap, then (w0,w1) (w2,w1) for
 * each old tap, oldest first, then shift,656 | pos | neg | 2^skip.
 * Each step loads the x and weight words for the step after the next. */
/* One macro for each step parity: kind 0 full, 1 single, 2 cross or first. */
.macro ce kind, slot         /* even step: x in R0, weights in R2 */
  .if \kind == 0
    A1 += R0.H * R2.H, A0 += R0.L * R2.L (IS) || R2 = [I1++] \slot;
  .elseif \kind == 1
    A0 += R0.H * R2.L (IS) || R2 = [I1++] \slot;
  .else
    A1 = R0.H * R2.H, A0 = R0.L * R2.L (IS) || R2 = [I1++] \slot;
  .endif
.endm
.macro co kind, slot         /* odd step: x in R1, weights in R3 */
  .if \kind == 0
    A1 += R1.H * R3.H, A0 += R1.L * R3.L (IS) || R3 = [I1++] \slot;
  .elseif \kind == 1
    A0 += R1.L * R3.L (IS) || R3 = [I1++] \slot;
  .else
    A1 += R1.L * R3.H, A0 += R1.H * R3.L (IS) || R3 = [I1++] \slot;
  .endif
.endm

/* An E tap is a full step (h0,h1) and a single (h2). An O tap is a single
 * (h0) and a cross step: h1*w1 from the high weight, h2*w2 from the low.
 * The x loads of a tap fetch the next tap; next is its layout. */
.macro ctaps first, count, slot
    .set lay, \first
    .set left, \count
  .rept \count
    .set left, left-1
    .if left == 0
      .if lay
        ce 0, "\slot"
        co 1
      .else
        ce 1, "\slot"
        co 2
      .endif
    .else
      .if lay
        ce 0, "|| R0 = [I0++]"
        .if left == 1
          co 1, "|| R1 = [I0++M2]"
        .else
          co 1, "|| R1 = [I0++M0]"
        .endif
      .else
        ce 1, "|| R0 = [I0++]"
        .if left == 1
          co 2, "|| R1 = [I0++M2]"
        .else
          co 2, "|| R1 = [I0++M1]"
        .endif
      .endif
    .endif
    .set lay, 1-lay
  .endr
.endm

/* The two newest steps load the first old tap; b is its second word. */
.macro cnewest count, first
    ce 2, "|| R0 = [I0++]"
  .if \count == 1
    co 0, "|| R1 = [I0++M2]"
  .elseif \first
    co 0, "|| R1 = [I0++M1]"
  .else
    co 0, "|| R1 = [I0++M0]"
  .endif
.endm

.macro cact12 end
    A0 += A1 || R4 = [I1++] || [P3++] = R7;
    A0 = ASHIFT A0 BY R2.L || R5 = [I1++M3] || R7 = [P3];
    R0 = A0;
    R6.L = R0 + R3 (RND12);
    R1 = R0.H * R2.H (IS);
    R3.L = R1 + R4 (RND12);
    R6 = MAX(R6, R3) (V) || R2 = [I1++] || R0 = [P0++];
    R1 = R6.L * R5.L (IS) || W[P2++P4] = R6.L;
  .if \end
2:
  .endif
    R7 = R7 + R1 (NS) || R3 = [I1++] || R1 = [P0++];
.endm

.macro cact8 end
    A0 += A1 || R4 = [I1++] || [P3++] = R7;
    A0 = ASHIFT A0 BY R2.L || R5 = [I1++M3] || R7 = [P3];
    R0 = A0;
    R6 = R0 + R3 (S);
    R0 >>>= 12;
    R1 = 41 (X);
    R0 *= R1;
    R0 = R0 + R4;
    R6 = MAX(R6, R0) || R2 = [I1++] || R0 = [P0++];
    R6 = R6 << 8 (S);
    R6 >>>= 16;
    R1 = ASHIFT R6 BY R5.L || W[P2++P4] = R6.L;
  .if \end
2:
  .endif
    R7 = R7 + R1 (NS) || R3 = [I1++] || R1 = [P0++];
.endm

/* nam_mono*(work, geo, stream) */
.macro monok name, first, count, act, len, fix
    .align 4
    .global _\name
_\name:
    [--SP] = (R7:4, P5:3);
    P5 = R0; P1 = R1; I1 = R2;
    R3 = NAM_WCUR (X); R0 = R0 + R3;
    R3 = [P1++]; R0 = R0 - R3; I0 = R0;
    R3 = [P1++]; M0 = R3;
    R3 = [P1++]; M1 = R3;
    R3 = [P1++]; M2 = R3;
    R3 = -(4*\len-4) (X); M3 = R3;
    P0 = NAM_CUR; P0 = P5 + P0;
    P3 = NAM_SKC-4; P3 = P5 + P3;
    P2 = NAM_CUR+6; P2 = P5 + P2;
    P4 = 8;
    R7 = [P3];
    R0 = [P0++]; R1 = [P0++];
    R2 = [I1++]; R3 = [I1++];
    P1 = 32;
    LSETUP (1f, 2f) LC0 = P1;
1:
    cnewest \count, \first
    ctaps \first, \count
    \act 0
    cnewest \count, 1-\first
  .if \fix
    ctaps 1-\first, \count, "|| R5 = [I0--]"
  .else
    ctaps 1-\first, \count
  .endif
    \act 1
    [P3++] = R7;
    (R7:4, P5:3) = [SP++];
    RTS;
.endm

monok nam_mono6,   0, 5,  cact12, 16, 1
monok nam_mono6s,  0, 5,  cact8,  16, 1
monok nam_mono15,  1, 14, cact12, 34, 0
monok nam_mono15s, 1, 14, cact8,  34, 0

/* ------------------------------------------------------------------- mix
 * h'[c] = round((a0*m0 + a1*m1 + a2*m2 + h[c]*m3) << shift >> 16).
 * Stream: (m0,m0') (m1,m1') (m2,m2') (m3,m3') for rows 0 and 1, their two
 * shifts unless both are direct, (m0,m1) (m3,m2) for row 2, its shift
 * unless direct. cur holds (h0,h1) (h2,a2); aout holds (a0,a1).
 * The loop end label 2 is inside the last macro of each body.
 * Stores lag the results: each one uses a later instruction's free slot.
 * The packed block gets (h0,h1) | h2 | h0 | (h1,h2) for each frame pair. */
.macro mrows both, last, odd
  .if \both
    A1 = R0.L * R3.H, A0 = R0.L * R3.L || R4 = [I1++] || [P1++] = R7;
  .else
    A1 = R0.L * R3.H, A0 = R0.L * R3.L (IS) || R4 = [I1++] || [P1++] = R7;
  .endif
  .if \both
    .if \odd
    A1 += R0.H * R4.H, A0 += R0.H * R4.L || R3 = [I1++] || [I3++] = R6;
    .else
    A1 += R0.H * R4.H, A0 += R0.H * R4.L || R3 = [I1++] || W[I3++] = R6.L;
    .endif
    A1 += R2.H * R3.H, A0 += R2.H * R3.L || R4 = [I1++] || R7.H = W[I2++];
    .if \odd
    A1 += R1.H * R4.H, A0 += R1.L * R4.L || R3 = [I1++] || W[I3++] = R7.L;
    .else
    A1 += R1.H * R4.H, A0 += R1.L * R4.L || R3 = [I1++] || [I3++] = R5;
    .endif
  .else
    .if \odd
    A1 += R0.H * R4.H, A0 += R0.H * R4.L (IS) || R3 = [I1++] || [I3++] = R6;
    .else
    A1 += R0.H * R4.H, A0 += R0.H * R4.L (IS) || R3 = [I1++] || W[I3++] = R6.L;
    .endif
    A1 += R2.H * R3.H, A0 += R2.H * R3.L (IS) || R4 = [I1++] || R7.H = W[I2++];
    .if \odd
    A1 += R1.H * R4.H, A0 += R1.L * R4.L (IS) || R3 = [I1++] || W[I3++] = R7.L;
    .else
    A1 += R1.H * R4.H, A0 += R1.L * R4.L (IS) || R3 = [I1++] || [I3++] = R5;
    .endif
    A0 = ASHIFT A0 BY R3.L || R4 = [I1++];
    A1 = ASHIFT A1 BY R4.L || R3 = [I1++];
  .endif
  .if \last
    R6.L = A0, R6.H = A1 || R4 = [I1++M3] || R1 = [P0++];
    A1 = R0.H * R3.H, A0 = R0.L * R3.L || [P1++] = R6;
    A1 += R2.H * R4.H, A0 += R2.L * R4.L || R3 = [I1++] || R0 = [P2++];
    R7.L = (A0 += A1) || R2 = [P0++];
  .else
    R6.L = A0, R6.H = A1 || R4 = [I1++] || R1 = [P0++];
    A1 = R0.H * R3.H, A0 = R0.L * R3.L (IS) || R5 = [I1++M3] || [P1++] = R6;
    A1 += R2.H * R4.H, A0 += R2.L * R4.L (IS) || R3 = [I1++] || R0 = [P2++];
    A0 += A1;
    A0 = ASHIFT A0 BY R5.L;
    R7.L = A0 || R2 = [P0++];
  .endif
  .if \odd
2:  R5 = PACK(R7.L, R6.H);
  .endif
.endm

/* nam_mix*(work, stream) */
.macro mixk name, both, last
    .align 4
    .global _\name
_\name:
    [--SP] = (R7:4, P5:3);
    P5 = R0; I1 = R1;
    R2 = ASTAT; [--SP] = R2; BITSET(R2,8); ASTAT = R2;
    R3 = -(4*(9-2*\both-\last)-4) (X); M3 = R3;
    R2 = NAM_DRY (X); R2 = R0 + R2; I2 = R2;
    R2 = NAM_WCUR-6 (X); R2 = R0 + R2; I3 = R2;
    P0 = NAM_CUR; P0 = P5 + P0;
    P1 = NAM_HOT; P1 = P5 + P1;
    P2 = NAM_AOUT; P2 = P5 + P2;
    R0 = [P2++]; R1 = [P0++]; R2 = [P0++]; R3 = [I1++];
    P3 = 32;
    LSETUP (1f, 2f) LC0 = P3;
1:
    mrows \both, \last, 0
    mrows \both, \last, 1
    [P1++] = R7;
    W[I3++] = R6.L;
    [I3++] = R5;
    R2 = [SP++]; ASTAT = R2;
    (R7:4, P5:3) = [SP++];
    RTS;
.endm

mixk nam_mix0, 0, 0
mixk nam_mix1, 1, 0
mixk nam_mix2, 0, 1
mixk nam_mix3, 1, 1

