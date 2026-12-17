#!/bin/sh
# run bcg729's testCampaign for one variant in the current directory
# usage: run_campaign.sh <bcg729_impl_supported> <variant> <perl>
set -e
[ "$2" = plain ] || "$1" "$2" || exit $?
# outputs of a previous run (maybe of another variant) must not be compared
find patterns/ -name '*.out' -delete
status=0
"$3" ./testCampaign all || status=$?
# testCampaign ignores the exit status of the block tests and only compares the outputs:
# a missing or empty .out (test binary not found, crashed, exited early) is a failure
missing=0
for f in $(find patterns/ -name '*.in'); do
	if [ ! -s "${f%.in}.out" ]; then
		echo "no output for $f" >&2
		missing=$((missing + 1))
	fi
done
if [ $missing -ne 0 ]; then
	echo "$missing test inputs produced no output" >&2
	exit 1
fi
exit $status
