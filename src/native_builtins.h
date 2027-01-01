/* native_builtins.h
 *
 * Shared argument validation for the machine-native builtins (eval, apply,
 * map/mapcar/for-each/filter). Both the ordinary C builtin bodies and the
 * machine jump/iteration paths in eval.c call these helpers so error types,
 * messages and validation order cannot drift.
 */

#ifndef NATIVE_BUILTINS_H
#define NATIVE_BUILTINS_H

#include "../include/lisp.h"

/* Validate eval's arguments and return the expression to evaluate. */
LispObject *lisp_check_eval_args(Lisp *L, LispObject *args);

/* Validate apply's arguments and return the function and argument list. */
void lisp_check_apply_args(Lisp *L, LispObject *args, LispObject **func_out, LispObject **arglist_out);

/* Validate map/mapcar/for-each/filter arguments. WHO is the message name
 * ("map" for both map and mapcar, matching the existing builtin messages). */
void lisp_check_iter_args(Lisp *L, const char *who, LispObject *args, LispObject **func_out, LispObject **list_out);

#endif /* NATIVE_BUILTINS_H */
