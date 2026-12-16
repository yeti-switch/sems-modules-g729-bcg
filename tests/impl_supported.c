/* exit 0 if the named bcg729 variant can run on this CPU, 77 if not, 2 if not built */
#include "bcg729_dispatch.h"

#include <stdio.h>

int main(int argc, char *argv[])
{
    const bcg729_impl_t *impl;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <variant>\n", argv[0]);
        return 2;
    }
    impl = bcg729_impl_find(argv[1]);
    if (!impl) {
        fprintf(stderr, "variant '%s' is not built\n", argv[1]);
        return 2;
    }
    if (!bcg729_impl_supported(impl)) {
        printf("variant '%s' is not supported by this CPU, skipping\n", argv[1]);
        return 77;
    }
    return 0;
}
