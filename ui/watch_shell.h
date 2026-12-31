#ifndef WATCH_SHELL_H
#define WATCH_SHELL_H

#include "companion.h"

void watch_shell_init(void);
void watch_shell_handle_key(char key);
void watch_shell_on_companion_msg(const companion_msg_t *msg);
void watch_shell_set_network(int up);
/* Advances timers and redraws if anything visible changed. */
void watch_shell_update(void);

#endif
