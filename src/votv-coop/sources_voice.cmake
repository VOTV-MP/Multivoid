# votv-coop/sources_voice.cmake -- the voice chat (src/coop/voice/), one per line.
#
# Split from sources.cmake when that list neared the 800-line cap. sources.cmake includes this and
# appends VOTVCOOP_VOICE_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_VOICE_SOURCES
    src/coop/voice/voice_chat.cpp
    src/coop/voice/voice_capture.cpp
    src/coop/voice/voice_keys.cpp
    src/coop/voice/voice_engine_play.cpp
    src/coop/voice/voice_gain.cpp
    src/coop/voice/echo_canceller.cpp
    src/coop/voice/noise_suppressor.cpp
    src/coop/voice/noise_model.cpp
    src/coop/voice/voice_walls.cpp
    src/coop/voice/voice_places.cpp
    src/coop/voice/voice_playback.cpp
    src/coop/voice/radio_fx.cpp
    src/coop/voice/radio_signal.cpp
    src/coop/voice/jam.cpp
    src/coop/voice/walkie.cpp
    src/coop/voice/toy_voice_table.cpp
    src/coop/voice/toy_stands.cpp
    src/coop/voice/toy_voice_host.cpp
    src/coop/voice/toy_voice_client.cpp
    src/coop/voice/toy_voice_words.cpp
)
