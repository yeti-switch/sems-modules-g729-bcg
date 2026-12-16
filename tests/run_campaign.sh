#!/bin/sh
# run bcg729's testCampaign for one variant in the current directory
# usage: run_campaign.sh <bcg729_impl_supported> <variant> <perl>
set -e
[ "$2" = plain ] || "$1" "$2" || exit $?
# outputs of a previous run (maybe of another variant) must not be compared
find patterns/ -name '*.out' -delete
exec "$3" ./testCampaign all
