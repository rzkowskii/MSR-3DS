#include "msr_lang.h"
int msrLangFrom3ds(int c){
  static const signed char m[]={MSRL_JA,MSRL_EN,MSRL_FR,MSRL_DE,MSRL_IT,MSRL_ES};
  return (c>=0 && c<6) ? m[c] : MSRL_EN;
}
int msrLangForCity(int homeCity,int cl){
  if(homeCity==MSRC_SANFRAN) return MSRL_US;
  if(homeCity==MSRC_LONDON)  return cl;
  return MSRL_JA;
}
int msrLangPort(int cfg){
  int l=msrLangFrom3ds(cfg);
  return (l==MSRL_JA||l==MSRL_DE||l==MSRL_FR||l==MSRL_ES) ? l : MSRL_US;
}
int msrLangTextTable(int l){
  return (l==MSRL_IT||l==MSRL_US||l<0||l>6) ? MSRL_EN : l;
}
