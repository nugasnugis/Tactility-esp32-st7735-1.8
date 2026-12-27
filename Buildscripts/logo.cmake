if (DEFINED ENV{ESP_IDF_VERSION})
    set(NNOS_TARGET "ESP-IDF")
else ()
    set(NNOS_TARGET "Simulator")
endif ()

string(ASCII 27 Esc)
set(ColorReset "${Esc}[m")
set(Cyan "${Esc}[36m")
set(Grey "${Esc}[37m")
set(White "${Esc}[1;37m")

message("\n\n\
  ${Cyan}███╗   ██╗███╗   ██╗ ██████╗ ███████╗\n\
  ${Cyan}████╗  ██║████╗  ██║██╔═══██╗██╔════╝\n\
  ${Cyan}██╔██╗ ██║██╔██╗ ██║██║   ██║███████╗\n\
  ${Cyan}██║╚██╗██║██║╚██╗██║██║   ██║╚════██║\n\
  ${Cyan}██║ ╚████║██║ ╚████║╚██████╔╝███████║\n\
  ${Cyan}╚═╝  ╚═══╝╚═╝  ╚═══╝ ╚═════╝ ╚══════╝\n\
  ${White}NNOS ${Cyan}${TACTILITY_VERSION}${Grey} | ${NNOS_TARGET}${ColorReset}\n")
