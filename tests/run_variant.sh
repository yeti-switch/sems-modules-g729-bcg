#!/bin/sh
# run a test program of one variant, skipped (77) if the CPU cannot run the variant
# usage: run_variant.sh <bcg729_impl_supported> <variant> <program> [arguments...]
supported=$1
variant=$2
shift 2
[ "$variant" = plain ] || "$supported" "$variant" || exit $?
exec "$@"
