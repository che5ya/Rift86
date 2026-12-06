#ifndef RIFT86_RUNNER_CLI_H
#define RIFT86_RUNNER_CLI_H
#include <stdio.h>
int r86_run_cli(int argc, char **argv);
FILE *r86_open_input(const char *path);
#endif
