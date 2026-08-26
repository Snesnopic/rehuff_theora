#if !defined(_huffenc_H)
# define _huffenc_H (1)
# include "huffman.h"
/*For TH_VP31_HUFF_CODES. Declaring it here as well would give it c++ language
   linkage in whatever includes this, while the public header declares it as
   extern "C", and the two are different symbols to a compiler that mangles
   variables.*/
# include "theora/theoraenc.h"



int oc_huff_codes_pack(oggpack_buffer *_opb,
 const th_huff_code _codes[TH_NHUFFMAN_TABLES][TH_NDCT_TOKENS]);



#endif
