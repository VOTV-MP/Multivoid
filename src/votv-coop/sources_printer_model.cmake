# votv-coop/sources_printer_model.cmake -- the printer model that crosses to a guest (src/coop/printer_model/), one per line.
#
# sources.cmake includes this and appends VOTVCOOP_PRINTER_MODEL_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_PRINTER_MODEL_SOURCES
    src/coop/printer_model/model_refusal.cpp
    src/coop/printer_model/model_names.cpp
    src/coop/printer_model/model_text.cpp
    src/coop/printer_model/model_cfg.cpp
    src/coop/printer_model/model_file.cpp
    src/coop/printer_model/model_png.cpp
    src/coop/printer_model/model_folder.cpp
    src/coop/printer_model/model_worker.cpp
    src/coop/printer_model/model_tree.cpp
    src/coop/printer_model/model_convert.cpp
    src/coop/printer_model/model_rows.cpp
    src/coop/printer_model/model_expand.cpp
    src/coop/printer_model/model_work.cpp
    src/coop/printer_model/printer_model.cpp
    src/coop/printer_model/printer_model_host.cpp
    src/coop/printer_model/printer_model_guest.cpp
    src/coop/printer_model/model_selftest.cpp
    src/coop/printer_model/model_selftest_file.cpp
    src/coop/printer_model/model_selftest_rows.cpp
)
