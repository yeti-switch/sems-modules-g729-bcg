#!/bin/sh
# Writes debian/changelog from the git history (debian/changelog is not kept in git), so that the
# package version, and the module version taken from it (MODULE_VERSION, core.show.modules), name
# the commit built:
#
#   - one entry per release tag vX.Y.Z, version X.Y.Z, listing the subjects of the commits since
#     the previous release tag; author and date are those of the tagged commit
#   - commits after the last release tag: a snapshot entry X.Y.ZgitNgHASH (N commits after
#     vX.Y.Z, at commit HASH; 0.0.0gitNgHASH before the first release), which sorts after X.Y.Z
#     and before the next release
#
# Versions are digits, dots and lowercase letters only: what sems' module.rules.txt reads from
# debian/changelog as the module version (it takes X.Y.Z, letters allowed in Z).
#
#   gen-changelog.sh            write debian/changelog
#   gen-changelog.sh --version  print only the version of the top entry
#
# N counts the first-parent history (a merged pull request is one step). The entries list the
# commits of every merged branch, without the merge commits and the squashed history of the
# third_party subtrees ("Squashed '<dir>/' content from commit ...").
set -eu

cd "$(dirname "$0")/.."
package=$(sed -n 's/^Source: *//p' debian/control)

# a shallow clone has neither the whole history nor the tags: the version would be wrong
if [ "$(git rev-parse --is-shallow-repository)" = true ]; then
	echo "$0: shallow git clone: the version is counted from the whole history and the tags" >&2
	exit 1
fi

# release tags reachable from HEAD, lowest version first (v0.1.9 before v0.1.10)
tags=$(git tag --merged HEAD --sort=v:refname | grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' || true)
last=$(printf '%s\n' "$tags" | sed '/^$/d' | tail -n 1)

if [ -n "$last" ]; then
	since=$(git rev-list --count --first-parent "$last..HEAD")
	base=${last#v}
else
	since=$(git rev-list --count --first-parent HEAD)
	base=0.0.0
fi
if [ "$since" -eq 0 ]; then
	version=$base
else
	version=${base}git${since}g$(git rev-parse --short=7 HEAD)
fi

if [ "${1:-}" = --version ]; then
	echo "$version"
	exit 0
fi

# entry <version> <commit range> <commit the trailer is taken from>
entry() {
	echo "$package ($1) stable; urgency=medium"
	echo
	changes=$(git log --no-merges --invert-grep --grep="^Squashed '" --format='  * %s' "$2")
	# printf, not echo: dash's echo would read backslashes in the subjects (\c, \n)
	printf '%s\n' "${changes:-  * no changes}"
	echo
	git log -1 --format=' -- %an <%ae>  %aD' "$3"
	echo
}

{
	if [ "$since" -ne 0 ]; then
		entry "$version" "${last:+$last..}HEAD" HEAD
	fi
	# release tags, newest first, each with the commits since the one before it
	printf '%s\n' "$tags" | sed '/^$/d' | awk '{ a[NR] = $0 } END { for (i = NR; i > 0; i--) print a[i], a[i - 1] }' |
		while read -r tag prev; do
			entry "${tag#v}" "${prev:+$prev..}$tag" "$tag"
		done
} >debian/changelog.tmp
mv debian/changelog.tmp debian/changelog
