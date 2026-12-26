/* C calling R++:
 *   python -m rpp build examples/parser.rpp
 *   clang -DRPP_NO_MAIN -Ibuild build/parser.c examples/call_parser.c -o build/demo
 */
#include <inttypes.h>
#include <stdio.h>
#include "parser.h"

int main(void) {
    const uint64_t text[] = {'3', '1', '3', '3', '7'};
    rt_slice out = rpp_parse((rt_slice){text, 5});
    if (out.data[0]) printf("C got %" PRIu64 " from R++\n", out.data[1]);
    parser_free_all();
    return 0;
}
