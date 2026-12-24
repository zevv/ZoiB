/* Blackfin struct work, byte offsets. Shared by znam_model.h and layer.S. */
#ifndef NAM_L1_H
#define NAM_L1_H
#define NAM_HOT     16      /* after four pool pointers: one scratch word */
#define NAM_CUR     20      /* 64 frames (h0,h1) (h2,dry or third activation) */
#define NAM_AOUT    532     /* 64 words (a0,a1) */
#define NAM_SKAB    788     /* 64 pairs of skip sums, channels 0 and 1 */
#define NAM_SKC     1300    /* 64 skip sums, channel 2 */
#define NAM_DRY     1556    /* 64 dry samples */
#define NAM_WIN     1684    /* packed history window, 6 bytes for each frame */
#define NAM_WCUR    (NAM_WIN+1956)  /* frame 326: the current block */
#define NAM_RINGS   4032    /* one history, 1092 bytes */
#define NAM_WORK    5124
#endif
