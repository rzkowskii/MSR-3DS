/* Language selection (clean-room). Table ids = the original's (name table 0x8c116e00):
 * 0 Japanese 1 English 2 German 3 French 4 Spanish 5 Italian 6 American.
 * Evidence: qa/evidence/F4-language-settings.md. */
#ifndef MSR_LANG_H
#define MSR_LANG_H
enum { MSRL_JA=0, MSRL_EN, MSRL_DE, MSRL_FR, MSRL_ES, MSRL_IT, MSRL_US };
enum { MSRC_SANFRAN, MSRC_LONDON, MSRC_TOKYO };
/* 3DS CFG_Language (0 JP,1 EN,2 FR,3 DE,4 IT,5 ES,6 ZH,...) -> console language
 * in Dreamcast flash numbering (0 JP,1 EN,2 DE,3 FR,4 ES,5 IT). */
int msrLangFrom3ds(int cfg);
/* The original's rule (FUN_8c015a60, run once at boot): the language follows the
 * HOME city (word 0x8c1ac248), not the circuit being raced. The USA disc's home
 * city is San Francisco, so it always shows American and never asks the console. */
int msrLangForCity(int homeCity, int consoleLang);
/* The port's rule (docs/DECISIONS.md D12): the console picks German, French,
 * Spanish or Japanese; anything else gets this disc's own English (American). */
int msrLangPort(int cfg3ds);
/* Value kept in SavesSettings.language: JA/EN/DE/FR/ES (IT and US count as EN). */
int msrLangTextTable(int lang);
#endif
