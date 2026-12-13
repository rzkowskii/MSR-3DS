#ifndef MSR_BUILD_ID_H
#define MSR_BUILD_ID_H
/* Build identification shown in the log header, the debug footer and the render log.
 * Lane 6.4 reproducible build: __DATE__ and __TIME__ are not used, so two builds of the same
 * source are byte-identical. proto/Makefile passes -DMSR_BUILD_ID="<first 8 hex of the sha256 of
 * every source file and the Makefile>"; other builds (host harness) get "dev". */
#ifndef MSR_BUILD_ID
#define MSR_BUILD_ID "dev"
#endif
#endif
