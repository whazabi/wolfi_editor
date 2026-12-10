#!/bin/sh
# Creates the certificates for quic_check. These are for the check only: the
# real setup will create each private key on the machine that uses it.
set -eu
out="${1:-certs}"
if [ -e "$out" ]; then
    echo "$out already exists; remove it first to create new certificates." >&2
    exit 1
fi
umask 077
mkdir -p "$out"
cd "$out"

authority() { # <file> <name>
    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 365 \
        -subj "/CN=$2" -addext "basicConstraints=critical,CA:TRUE" \
        -addext "keyUsage=critical,keyCertSign,cRLSign" \
        -keyout "$1.key" -out "$1.crt" 2>/dev/null
}

certificate() { # <file> <authority> <serverAuth|clientAuth>
    openssl req -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes \
        -subj "/CN=wolfi-check-$1" -keyout "$1.key" -out "$1.csr" 2>/dev/null
    printf 'basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=%s\n' "$3" > ext
    openssl x509 -req -in "$1.csr" -CA "$2.crt" -CAkey "$2.key" -CAcreateserial \
        -days 365 -extfile ext -out "$1.crt" 2>/dev/null
    rm "$1.csr" ext
}

authority ca wolfi-check-authority
authority foreign-ca wolfi-check-foreign-authority
certificate server ca serverAuth
certificate client ca clientAuth
certificate unlisted ca clientAuth
certificate foreign foreign-ca clientAuth
# Nothing needs the authorities' keys any more.
rm -f ca.key foreign-ca.key foreign-ca.crt ./*.srl
echo "Created $(pwd)"
