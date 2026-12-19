#ifndef SB_LIVEGUIDE_H
#define SB_LIVEGUIDE_H

#include <stdint.h>

int liveguide_open(uint64_t channel, void (*watch)(uint64_t));
void liveguide_close(void);
int liveguide_on(void);
int liveguide_available(void);
int liveguide_key(int key);
void liveguide_draw(int pointer);

#endif
