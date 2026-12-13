# Bettet eine Binärdatei als C++-Array ein (für Schriften, damit auch die Web-Version sie hat).
# Erzeugt: extern const unsigned char SYMBOL[]; extern const unsigned int SYMBOL_size;
function(embed_file INPUT SYMBOL OUTPUT)
  file(READ "${INPUT}" HEX HEX)
  string(LENGTH "${HEX}" LEN)
  math(EXPR SIZE "${LEN} / 2")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," BYTES "${HEX}")
  file(WRITE "${OUTPUT}"
    "// Automatisch erzeugt aus ${INPUT}\n"
    "extern const unsigned char ${SYMBOL}[] = {${BYTES}};\n"
    "extern const unsigned int ${SYMBOL}_size = ${SIZE};\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${INPUT}")
endfunction()
