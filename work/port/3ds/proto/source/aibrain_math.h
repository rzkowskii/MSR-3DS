#ifndef MSR_AIBRAIN_MATH_H
#define MSR_AIBRAIN_MATH_H
/* Retail single-precision exp/log (bit-exact against the project oracle). Errors go to
 * aiMsrErrno (aidriver_math.h), as the wrappers store 0x44c/0x44d at 0x8c545754. */
float aiMsrExp(float x); /* 0x8c0df234 -> 0x8c0eb958 */
float aiMsrLog(float x); /* 0x8c0df414 -> 0x8c0ebad0 */
#endif
