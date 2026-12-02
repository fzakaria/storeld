/*
 * xnix-emu: boot the monitor and a closure on the small machine.
 *
 *   xnix-emu [--trace] <monitor.bin> <closure.img>
 *
 * The console goes to standard output and the exit status is the
 * machine's. With --trace, every trap out of user mode and every
 * return to user mode is printed to standard error.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rv64.h"

/* Instructions per call of emu_run, and how many calls before giving up. */
#define BUDGET 1000000ull
#define MAX_BUDGETS 10000

/* Exit statuses of xnix-emu itself, as opposed to the machine's. */
enum exit_status { EXIT_USAGE = 64, EXIT_NO_INPUT = 66, EXIT_RUNAWAY = 70 };

void emu_host_putchar(int c) { putchar(c); }

/* Read the file at path into RAM at offset. */
static void load_file(const char *path, unsigned long long offset) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    exit(EXIT_NO_INPUT);
  }

  size_t read = fread(emu_ram() + offset, 1, EMU_RAM_SIZE - offset, file);
  if (read == 0 || !feof(file)) {
    fprintf(stderr, "%s: empty, or too large for the machine\n", path);
    exit(EXIT_NO_INPUT);
  }
  fclose(file);
}

int main(int argc, char **argv) {
  int trace = 0;
  int first = 1;
  if (argc > 1 && strcmp(argv[1], "--trace") == 0) {
    trace = 1;
    first = 2;
  }
  if (argc - first != 2) {
    fprintf(stderr, "usage: xnix-emu [--trace] <monitor.bin> <closure.img>\n");
    return EXIT_USAGE;
  }

  emu_reset();
  load_file(argv[first], 0);
  load_file(argv[first + 1], EMU_CLOSURE_OFFSET);

  for (int i = 0; i < MAX_BUDGETS; i++) {
    enum emu_event event = emu_run(BUDGET);
    const struct emu_report *report = emu_last_report();

    if (event == EMU_HALT) {
      fflush(stdout);
      return (int)report->exit_code;
    }
    if (!trace) {
      continue;
    }

    /* The console is line buffered, so flush to keep the two streams in order. */
    fflush(stdout);
    if (event == EMU_TRAP) {
      fprintf(stderr, "[trap   step %llu cause %llu pc 0x%llx insn 0x%08x tval 0x%llx]\n",
              (unsigned long long)report->steps, (unsigned long long)report->cause,
              (unsigned long long)report->pc, report->insn, (unsigned long long)report->tval);
    }
    if (event == EMU_RESUME) {
      fprintf(stderr, "[resume step %llu pc 0x%llx]\n", (unsigned long long)report->steps,
              (unsigned long long)report->resume_pc);
    }
  }

  fprintf(stderr, "xnix-emu: the machine did not power off\n");
  return EXIT_RUNAWAY;
}
