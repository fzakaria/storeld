/* What sshd wants from libsystemd: a way to report its state. */
#ifndef DEMO_SD_H
#define DEMO_SD_H

/* Tell the service manager state, such as "READY=1". The caller lends the string. */
long sd_notify(const char *state, unsigned long len);

#endif
