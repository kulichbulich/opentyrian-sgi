#!/bin/sh
# Build the package on the SGI, in the SGUG-RSE environment. Not as root.
#
#   sh build-on-sgi.sh [build directory] [rpmbuild option]
#
# The default is -ba (source and binary package) in /usr/tmp/ot-rpm, about two
# hours on a 195 MHz R10000. -bp only unpacks the sources, for a quick check.
# Needs from the SGUG repository: rpm-build, make, gcc. The source archives
# have to be here already, see fetch-sources.sh.
here=`dirname $0`; here=`cd $here; pwd`
top=${1:-/usr/tmp/ot-rpm}; what=${2:--ba}

PATH=/usr/sgug/bin:/usr/sgug/sbin:$PATH; export PATH
LD_LIBRARYN32_PATH=/usr/sgug/lib32:/usr/lib32:/lib32:/usr/lib:/lib; export LD_LIBRARYN32_PATH
LC_ALL=C; export LC_ALL

mkdir -p $top/SPECS $top/SOURCES $top/tmp || exit 1
cp $here/opentyrian2000.spec $top/SPECS/ || exit 1
cp $here/*.tar.gz $here/opentyrian2000.sh $here/README.SGUG $top/SOURCES/ || exit 1
HOME=$top; export HOME; cd $top || exit 1

echo "start `date`"
rpmbuild $what --define "_topdir $top" --define "_tmppath $top/tmp" SPECS/opentyrian2000.spec
rc=$?
echo "rc=$rc `date`"
exit $rc
