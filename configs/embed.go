// Package configs embeds the system files that scripts/install.sh installs,
// so that "ula doctor" can compare them with what is on the host.
package configs

import "embed"

//go:embed 90-ula-egress.nft 91-ula-connect.nft 90-ula.rules.polkit 90-ula.rules.udev ula-l2-egress.nft.in
//go:embed ulad.service ula-worker.service ula-tierc-broker.service ula-l2-egress.service ula-worker.slice ula.tmpfiles
var Files embed.FS
