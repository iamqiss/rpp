/* C calling R++:
 *   python -m rpp build examples/parser.rpp
 *   clang -DRPP_NO_MAIN -Ibuild build/parser.c examples/call_parser.c -o build/demo
 */
#include <inttypes.h>
#include <stdio.h>
#include "parser.h"

int main(void) {
    const uint64_t text[] = {'3', '1', '3', '3', '7'};
    rpps_Parsed out = rpp_parse((rt_slice){text, 5, 0});
    if (out.f_ok) printf("C got %" PRIu64 " from R++\n", out.f_value);
    parser_free_all();
    return 0;
}
