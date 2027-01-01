# votv-coop/sources_photo.cmake -- photographs (src/coop/photo/), one per line.
#
# sources.cmake includes this and appends VOTVCOOP_PHOTO_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_PHOTO_SOURCES
    src/coop/photo/album_header.cpp
    src/coop/photo/album_host.cpp
    src/coop/photo/album_ledger.cpp
    src/coop/photo/album_send.cpp
    src/coop/photo/album_sync.cpp
    src/coop/photo/album_view.cpp
    src/coop/photo/photo_flash_sync.cpp
)
