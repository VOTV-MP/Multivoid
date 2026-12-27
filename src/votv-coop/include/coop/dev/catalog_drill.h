// coop/dev/catalog_drill.h -- [dev] the drill of the Skins screen's tab "Model catalog", by posted clicks, one game at the
// main menu, against a server on the loopback that stands for the catalog's two hosts (the key catalog_base). The server
// and the drill share the folder <temp>/mv_catalog_serve: the drill writes the model files there and names the server's
// mode, and reads the server's log of requests. It empties the catalog's folder of downloaded files before the first open.
//
// page: the list, its pictures, the search, the 18+ switch, a model downloaded and worn, an adult one downloaded only, a
// model whose pictures lie beside it, a download cancelled, and one that goes on after the tab is left.
// hostile: pictures that are no picture or too big; then, over a list already taken, a set with a failing part, a list
// too big, a redirect and a refusal, each of which leaves the old set.
// pictures: the tab in English, Russian and Chinese, each said as `rig: SHOT <name>`.
// site: no server and no catalog_base; the real site's list, one search and one small model worn. By hand, before a release.
// The reds are coop/dev/catalog_red.h's: no_adult and lost_job run `page`, split_set runs `hostile`.
// The server's models are named mvdrill_..., so the run's skins are taken out of the skins folder with the drills' other files.
// Verdict 'rig: VERDICT catalog PASS|FAIL|INVALID'.

#pragma once

#include <windows.h>

namespace coop::dev::catalog_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::catalog_drill
