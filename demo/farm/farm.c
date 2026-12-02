/*
 * The farm: a program that calls one function in one library. Nothing
 * in this file knows about Xnix.
 */
#include <cow.h>

int main(void) {
  moo();
  return 0;
}
