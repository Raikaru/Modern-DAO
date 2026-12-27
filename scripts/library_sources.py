"""DAODecomp 594ba3b third-party lists and SDK preparation, adapted for isolated builds."""

import os

BASE_OB1 = [
    "/nologo",
    "/c",
    "/O2",
    "/Ob1",
    "/Oy",
    "/GS",
    "/EHsc",
    "/Gy",
    "/GF",
    "/MT",
    "/GR",
]

ZLIB_FILES = [
    f + ".c"
    for f in "adler32 compress crc32 deflate inffast inflate inftrees trees uncompr zutil".split()
]
JPEG_FILES = [
    f + ".c"
    for f in (
        "jcapimin jcapistd jccoefct jccolor jcdctmgr jchuff jcinit jcmainct jcmarker jcmaster jcomapi jcparam "
        "jcphuff jcprepct jcsample jctrans jdapimin jdapistd jdatadst jdatasrc jdcoefct jdcolor jddctmgr jdhuff "
        "jdinput jdmainct jdmarker jdmaster jdmerge jdphuff jdpostct jdsample jdtrans jerror jfdctflt jfdctfst "
        "jfdctint jidctflt jidctfst jidctint jidctred jquant1 jquant2 jutils jmemmgr jmemnobs"
    ).split()
]
EXPAT_FILES = ["xmlparse.c", "xmlrole.c", "xmltok.c"]
TINYXML_FILES = ["tinyxml.cpp", "tinystr.cpp", "tinyxmlerror.cpp", "tinyxmlparser.cpp"]

PATCH_FILE = "NXU_tinyxmlparser.cpp"


def prepare_source(folder, filename, wd):
    """Return path to compile for filename.

    Applies BioWare's 3 local edits to an ephemeral copy of NXU_tinyxmlparser.cpp
    inside wd (leaving the read-only PhysX 2.8.1 SDK untouched):
      - ReadName (0x008DE5A0): name->reserve(32);
      - ReadText (0x008DEE90): text->reserve(32);
      - TiXmlElement::Parse (0x008DF220): static TIXML_STRING endTag; endTag = "</" + value + ">";
    This also emits the atexit destructor thunk (0x00AD8FE0) and retains both
    NXU_tinystr.obj operator+ overloads (0x008DE080, 0x008DE120) for 1,042 / 1,042
    byte-exact NxuStream2 parity (dev/nxu-patch-plan.md).
    """
    src_path = os.path.join(folder, filename)
    if filename != PATCH_FILE:
        return src_path
    with open(src_path, "r", encoding="latin-1", newline="") as fp:
        text = fp.read()
    nl = "\r\n" if "\r\n" in text else "\n"
    hunks = (
        (
            '\t*name\t=\t"";' + nl + "\tassert(p);" + nl,
            '\t*name\t=\t"";' + nl + "\tname->reserve(32);" + nl + "\tassert(p);" + nl,
        ),
        (
            '\t*text\t=\t"";'
            + nl
            + "\tif (!trimWhiteSpace\t //\tcertain\ttags always\tkeep whitespace"
            + nl,
            '\t*text\t=\t"";'
            + nl
            + "\ttext->reserve(32);"
            + nl
            + "\tif (!trimWhiteSpace\t //\tcertain\ttags always\tkeep whitespace"
            + nl,
        ),
        (
            '\tTIXML_STRING endTag("</");'
            + nl
            + "\tendTag +=\tvalue;"
            + nl
            + '\tendTag +=\t">";'
            + nl,
            "\tstatic TIXML_STRING endTag;"
            + nl
            + '\tendTag = "</" + value + ">";'
            + nl,
        ),
    )
    for idx, (old, new) in enumerate(hunks, 1):
        count = text.count(old)
        assert count == 1, "%s: patch hunk %d expected 1 match, got %d" % (
            filename,
            idx,
            count,
        )
        text = text.replace(old, new, 1)
    dst_path = os.path.join(wd, filename)
    with open(dst_path, "w", encoding="latin-1", newline="") as fp:
        fp.write(text)
    return dst_path
