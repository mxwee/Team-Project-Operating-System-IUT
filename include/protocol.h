/* protocol.h (Integration protocol) - wire protocol for the job runner
 *
 * Framing: one message = one line ending in '\n', fields separated by spaces.
 * Always read in a loop (one write is not one read).
 *
 * Client -> server:
 *   SUBMIT <timeout> <priority> <command...>
 *   STATUS <id>
 *   CANCEL <id>
 *   FETCH <id>
 *
 * Server -> client:
 *   OK <text>        client prints <text>, exit 0
 *   UNKNOWN <id>     client prints "<id> UNKNOWN", exit 2
 *   FAIL <id> ALREADY FINISHED     stdout, exit 1
 *   NOT_FINISHED <id> NOT FINISHED stderr, exit 1
 *   OUTPUT <n>    then n raw bytes, exit 0
 *   ERR <reason>     client prints reason on stderr, exit 4
 *
 * Worker <-> server:
 *   HELLO <K>
 *   RUN <id> <timeout> <command...>
 *   CANCEL <id>
 *   REPORT <id> <n> <state...>   then n raw bytes of output
 */

#ifndef PROTOCOL_H
#define PROTOCOL_H

#define MAX_LINE 4096

#define REPLY_OK      "OK"
#define REPLY_UNKNOWN "UNKNOWN"
#define REPLY_ERR     "ERR"

#define EXIT_OK          0
#define EXIT_UNKNOWN_ID  2
#define EXIT_NO_CONNECT  3
#define EXIT_BAD         4

#endif