/********************************************************************
 *                                                                  *
 * THIS FILE IS PART OF THE OggTheora SOFTWARE CODEC SOURCE CODE.   *
 * USE, DISTRIBUTION AND REPRODUCTION OF THIS LIBRARY SOURCE IS     *
 * GOVERNED BY A BSD-STYLE SOURCE LICENSE INCLUDED WITH THIS SOURCE *
 * IN 'COPYING'. PLEASE READ THESE TERMS BEFORE DISTRIBUTING.       *
 *                                                                  *
 * THE Theora SOURCE CODE IS COPYRIGHT (C) 2002-2006                *
 * by the Xiph.Org Foundation http://www.xiph.org/                  *
 *                                                                  *
 ********************************************************************

  function: example rehuff application; optimizes the Huffman codes
   for Theora streams.
  last mod: $Id: rehuff.c,v 1.2 2004/03/24 19:12:42 derf Exp $

 ********************************************************************/

#if !defined(_REENTRANT)
#define _REENTRANT
#endif
#if !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#if !defined(_LARGEFILE_SOURCE)
#define _LARGEFILE_SOURCE
#endif
#if !defined(_LARGEFILE64_SOURCE)
#define _LARGEFILE64_SOURCE
#endif
#if !defined(_FILE_OFFSET_BITS)
#define _FILE_OFFSET_BITS 64
#endif

#include <stdio.h>
#include <stdlib.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#include "rehuff_theora.hpp"
#include "recode.h"
#include <algorithm>
#include <cstdarg>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

// diagnostics go to the caller's sink, or nowhere. variadic because it forwards
// straight to vfprintf
// NOLINTNEXTLINE(modernize-avoid-variadic-functions)
static void oc_logf(std::FILE *_log,const char *_fmt,...){
  if(_log==nullptr)return;
  va_list ap;
  va_start(ap,_fmt);
  vfprintf(_log,_fmt,ap);
  va_end(ap);
}




#define OC_MIN(_a,_b) ((_a)<(_b)?(_a):(_b))
#define OC_MAX(_a,_b) ((_a)>(_b)?(_a):(_b))






// huffenc.cpp defines a completely different struct under this same name, which
// is fine in c and undefined in c++. internal linkage keeps them apart.
namespace{

struct oc_huff_entry{
  oc_huff_entry *next;
  oc_huff_entry *children[2];
  ogg_int64_t    freq;
  int            token;
  int            min_token;
};

}



/*Fills in an array of Huffman codes given a Huffman tree.
  _entry:   The root of the current branch of the tree.
  _codes:   The array in which to store the codes.
  _pattern: The prefix required to reach the current branch of the tree.
  _nbits:   The number of bits in the prefix.*/
static void huff_codes_create(oc_huff_entry *_entry,
 th_huff_code _codes[TH_NDCT_TOKENS],int _pattern,int _nbits){
  oc_huff_entry *child0;
  oc_huff_entry *child1;
  child0=_entry->children[0];
  child1=_entry->children[1];
  /*An internal node always gets both children at once, so either both are set
     or this is a leaf. Testing for either one missing, rather than both, keeps
     a half built node out of the recursion instead of dereferencing null.*/
  if(child0==nullptr||child1==nullptr){
    th_huff_code *code;
    code=_codes+_entry->token;
    code->pattern=_pattern;
    code->nbits=_nbits;
  }
  else{
    _nbits++;
    huff_codes_create(child0,_codes,_pattern<<1,_nbits);
    huff_codes_create(child1,_codes,_pattern<<1|1,_nbits);
  }
}

/*Inserts an element into a singly linked list of Huffman tree nodes.
  The element is inserted in ascending order by frequency.
  _root:  The start of the list.
  _entry: The entry to insert.
  Return: The new head of the list. */
static oc_huff_entry *huff_list_ins(oc_huff_entry *_root,
 oc_huff_entry *_entry){
  oc_huff_entry **pnext;
  oc_huff_entry  *search;
  for(pnext=&_root,search=_root;search!=nullptr&&search->freq<_entry->freq;
   pnext=&search->next,search=search->next);
  _entry->next=search;
  *pnext=_entry;
  return _root;
}

/*Creates a list of Huffman tree nodes for the given frequency table, sorted in
   ascending order.
  _freqs: A list of frequency counts.
          All counts less than 1 will be upgraded to 1.
  Return: A pointer to the first tree node in the list.
          At this point, the nodes just form a list, and are not arranged in a
           single tree.*/
static oc_huff_entry *huff_list_create(oc_huff_entry _entries[TH_NDCT_TOKENS],
 const ogg_int64_t _freqs[TH_NDCT_TOKENS]){
  oc_huff_entry *root;
  int            ti;
  root=nullptr;
  for(ti=0;ti<TH_NDCT_TOKENS;ti++){
    oc_huff_entry *entry;
    /*Create a new entry for this value.*/
    entry=_entries+ti;
    entry->children[0]=entry->children[1]=nullptr;
    entry->token=ti;
    entry->min_token=ti;
    entry->freq=_freqs[ti]<<5;
    if(entry->freq<=0)entry->freq=1;
    root=huff_list_ins(root,entry);
  }
  return root;
}

/*Builds a complete Huffman code for a given frequency table.
  _codes: The array to store the Huffman codes in.
  _freqs: The frequency table to build the tree from.*/
static void huff_code_build(th_huff_code _codes[TH_NDCT_TOKENS],
 const ogg_int64_t _freqs[TH_NDCT_TOKENS]){
  oc_huff_entry  entries[(TH_NDCT_TOKENS<<1)-1];
  oc_huff_entry *root;
  oc_huff_entry *next;
  /*Create an initial sorted list of what will become the leaf nodes of the
     tree.*/
  root=huff_list_create(entries,_freqs);
  next=entries+TH_NDCT_TOKENS;
  /*Merge pairs of nodes until the tree is complete.*/
  while(root->next!=nullptr){
    oc_huff_entry *entry;
    entry=next++;
    entry->children[0]=root;
    entry->children[1]=root->next;
    /*Sort the codes so that the branch containing the smaller minimum token
       value is on the left.
      This ensures that a bitstream of all 0's decodes to an EOB token, which
       is useful if a packet gets truncated.*/
    if(root->next->min_token<root->min_token){
      entry->children[0]=root->next;
      entry->children[1]=root;
    }
    entry->min_token=entry->children[0]->min_token;
    entry->token=-1;
    entry->freq=root->freq+root->next->freq;
    root=huff_list_ins(root->next->next,entry);
  }
  /*Create the Huffman codes corresponding to the generated tree.*/
  huff_codes_create(root,_codes,0,0);
}

/*Builds a complete Huffman code for a given frequency table.
  _codes: The array to store the Huffman codes in.
  _freqs: The frequency table to build the tree from.*/
static void huff_code_buildi(th_huff_code _codes[TH_NDCT_TOKENS],
 const int _freqs[TH_NDCT_TOKENS]){
  ogg_int64_t freqs[TH_NDCT_TOKENS];
  int         ti;
  for(ti=0;ti<TH_NDCT_TOKENS;ti++)freqs[ti]=_freqs[ti];
  huff_code_build(_codes,freqs);
}

/*Prints C code for an array of Huffman codes.*/
static void huff_codes_print(std::FILE *_log,const char *_symbol,
 th_huff_code _codes[TH_NHUFFMAN_TABLES][TH_NDCT_TOKENS]){
  if(_log==nullptr)return;
  int maxlen;
  int ti;
  int tj;
  maxlen=0;
  fprintf(_log,"th_huff_code %s[TH_NHUFFMAN_TABLES][TH_NDCT_TOKENS]={",
   _symbol);
  for(ti=0;ti<TH_NHUFFMAN_TABLES;ti++){
    for(tj=0;tj<TH_NDCT_TOKENS;tj++){
      maxlen = std::max(_codes[ti][tj].nbits, maxlen);
    }
  }
  maxlen=maxlen+3>>2;
  for(ti=0;ti<TH_NHUFFMAN_TABLES;ti++){
    if(ti>0)fprintf(_log,",");
    fprintf(_log,"\n  {");
    for(tj=0;tj<TH_NDCT_TOKENS;tj++){
      if(tj>0)fprintf(_log,",");
      if((tj&3)==0)fprintf(_log,"\n    ");
      fprintf(_log,"{0x%0*X,%2i}",maxlen,
       _codes[ti][tj].pattern,_codes[ti][tj].nbits);
    }
    fprintf(_log,"\n  }");
  }
  fprintf(_log,"\n};\n");
}



/*Farthest point clustering and k-means clustering code based on work
   originally by Nathan E. Egge.*/

/*Compute the total number of tokens in a frequency count table.*/
int count_tokens(const int *_freqs,int _nfreqs){
  int ti;
  int c;
  c=0;
  /*LOOP VECTORIZES.*/
  for(ti=0;ti<_nfreqs;ti++)c+=_freqs[ti];
  return c;
}

/*Compute the quantized cross entropy of a given vector by counting the number
   of bits it takes to encode it with the Huffman table from another vector.*/
int count_bits(const int *_freqs,int _nfreqs,const th_huff_code *_codes){
  int ti;
  int c;
  c=0;
  for(ti=0;ti<_nfreqs;ti++)c+=_freqs[ti]*_codes[ti].nbits;
  return c;
}

using oc_tok_vec = struct oc_tok_vec;

struct oc_tok_vec{
  const int *freqs;
  int        entropy;
  int        dist;
  int        idx;
};

#define NDC_TOKENS  (TH_NDCT_TOKENS)
#define NAC_TOKENS  (TH_NDCT_TOKENS<<2)
#define NTOKENS_MAX (OC_MAX(NDC_TOKENS,NAC_TOKENS))

void oc_tok_vec_init(oc_tok_vec *_vec,const int *_freqs,int _nfreqs){
  th_huff_code codes[NTOKENS_MAX];
  int          ti;
  _vec->freqs=_freqs;
  for(ti=0;ti<_nfreqs;ti+=TH_NDCT_TOKENS)huff_code_buildi(codes+ti,_freqs+ti);
  _vec->entropy=count_bits(_freqs,_nfreqs,codes);
  _vec->dist=INT_MAX;
  _vec->idx=-1;
}

/*Farthest point clustering.
  At each step, a new cluster center is added that is the vector that is the
   farthest from any of the existing cluster centers.
  Return: The total number of wasted bits.*/
ogg_int64_t tok_vecs_fpc(std::FILE *_log,oc_tok_vec *_vecs,long _nvecs,
 int _nfreqs,int _cis[16]){
  ogg_int64_t ret;
  long        vi;
  int         best_ntoks;
  long        best_vi;
  int         ntoks;
  int         ti;
  int         cii;
  /*Initialize the first cluster as the frame with the most tokens.*/
  best_ntoks=-1;
  best_vi=-1;
  for(vi=0;vi<_nvecs;vi++){
    ntoks=count_tokens(_vecs[vi].freqs,_nfreqs);
    if(ntoks>best_ntoks){
      best_ntoks=ntoks;
      best_vi=vi;
    }
  }
  for(cii=0;cii<16;cii++){
    int          dist;
    int          max_dist;
    int          max_ntoks;
    th_huff_code codes[NTOKENS_MAX];
    // the codec counts cluster indices in an int
    _cis[cii]=static_cast<int>(best_vi);
    /*Build the optimal Huffman code for the new cluster center.*/
    for(ti=0;ti<_nfreqs;ti+=TH_NDCT_TOKENS){
      huff_code_buildi(codes+ti,_vecs[best_vi].freqs+ti);
    }
    /*Update cluster membership to see if the new cluster center is closer.*/
    max_dist=0;
    max_ntoks=0;
    ret=0;
    for(vi=0;vi<_nvecs;vi++){
      dist=count_bits(_vecs[vi].freqs,_nfreqs,codes)-_vecs[vi].entropy;
      if(dist<=_vecs[vi].dist){
        _vecs[vi].dist=dist;
        _vecs[vi].idx=cii;
      }
      else dist=_vecs[vi].dist;
      ret+=dist;
      ntoks=count_tokens(_vecs[vi].freqs,_nfreqs);
      /*The distances are inverse weighted by the number of tokens, so that we
         are measuring the average number of bits wasted, not the total.*/
      if(dist*static_cast<ogg_int64_t>(max_ntoks)>=max_dist*static_cast<ogg_int64_t>(ntoks)){
        max_dist=dist;
        max_ntoks=ntoks;
        best_vi=vi;
      }
    }
  }
  oc_logf(_log,"After FPC: %lli wasted bits.\n",static_cast<long long>(ret));
  return ret;
}

/*A single iteration of K-means clustering.
  New cluster centers are computed from the current cluster members, and then
   the numbers are redistributed to belong to the new closest clusters.
  Return: The total number of wasted bits.*/
ogg_int64_t tok_vecs_kmeans(std::FILE *_log,oc_tok_vec *_vecs,long _nvecs,
 int _nfreqs,th_huff_code _codes[16][NTOKENS_MAX],int *_converged){
  ogg_int64_t  freqs[16][NTOKENS_MAX];
  ogg_int64_t  ret;
  int          converged;
  long         vi;
  int          ti;
  int          ci;
  /*Gather the frequency statistics for all the clusters.*/
  memset(freqs,0,sizeof(freqs));
  for(vi=0;vi<_nvecs;vi++)for(ti=0;ti<_nfreqs;ti++){
    freqs[_vecs[vi].idx][ti]+=_vecs[vi].freqs[ti];
  }
  /*Build the new Huffman codes for these clusters.*/
  for(ci=0;ci<16;ci++)for(ti=0;ti<_nfreqs;ti+=TH_NDCT_TOKENS){
    huff_code_build(_codes[ci]+ti,freqs[ci]+ti);
  }
  /*Re-assign points into the new clusters.*/
  converged=1;
  ret=0;
  for(vi=0;vi<_nvecs;vi++){
    int old_idx;
    old_idx=_vecs[vi].idx;
    _vecs[vi].dist=INT_MAX;
    _vecs[vi].idx=0;
    for(ci=0;ci<16;ci++){
      int dist;
      dist=count_bits(_vecs[vi].freqs,_nfreqs,_codes[ci])-_vecs[vi].entropy;
      if(dist<=_vecs[vi].dist){
        _vecs[vi].dist=dist;
        _vecs[vi].idx=ci;
      }
    }
    if(_vecs[vi].idx!=old_idx)converged=0;
    ret+=_vecs[vi].dist;
  }
  oc_logf(_log,"After K-means: %lli wasted bits.\n",static_cast<long long int>(ret));
  *_converged=converged;
  return ret;
}

/*Initialize a set of token vectors from the given frame statistics.*/
long tok_vecs_init(std::vector<oc_tok_vec> &_dc_vecs,
 std::vector<oc_tok_vec> &_ac_vecs,const oc_frame_tok_hist *_tok_hists,
 long _ntok_hists){
  long vi;
  long fi;
  _dc_vecs.resize(static_cast<size_t>(_ntok_hists<<1));
  _ac_vecs.resize(static_cast<size_t>(_ntok_hists<<1));
  oc_tok_vec *dc_vecs=_dc_vecs.data();
  oc_tok_vec *ac_vecs=_ac_vecs.data();
  for(fi=vi=0;fi<_ntok_hists;fi++){
    oc_tok_vec_init(dc_vecs+vi,_tok_hists[fi].tok_hist[0][0],NDC_TOKENS);
    oc_tok_vec_init(ac_vecs+vi,_tok_hists[fi].tok_hist[0][1],NAC_TOKENS);
    vi++;
    oc_tok_vec_init(dc_vecs+vi,_tok_hists[fi].tok_hist[1][0],NDC_TOKENS);
    oc_tok_vec_init(ac_vecs+vi,_tok_hists[fi].tok_hist[1][1],NAC_TOKENS);
    vi++;
  }
  return vi;
}



using th_rehuff_ctx = struct th_rehuff_ctx;
using passthrough_ctx = struct passthrough_ctx;

struct th_rehuff_ctx{
  ogg_stream_state  to;
  ogg_stream_state  tp;
  ogg_page          og;
  std::vector<unsigned char> page_data;
  long              serialno;
  int               processing_headers;
  int               page_ready;
  ogg_int64_t       initial_gp;
  ogg_int64_t       initial_page_gp;
  th_info           ti;
  th_comment        tc;
  th_setup_info    *ts;
  th_rec_ctx       *tr;

  th_rehuff_ctx(const ogg_stream_state *_to,const th_info *_ti,
   int _processing_headers);
  ~th_rehuff_ctx();
  th_rehuff_ctx(const th_rehuff_ctx &)=delete;
  th_rehuff_ctx &operator=(const th_rehuff_ctx &)=delete;
};

th_rehuff_ctx::th_rehuff_ctx(const ogg_stream_state *_to,const th_info *_ti,
 int _processing_headers){
  /*Copy the preliminary data used to parse the BOS packet.*/
  memcpy(&to,_to,sizeof(to));
  serialno=_to->serialno;
  processing_headers=_processing_headers;
  memcpy(&ti,_ti,sizeof(ti));
  /*Init supporting Theora structures needed in header parsing */
  th_comment_init(&tc);
  ts=nullptr;
  // upstream left this uninitialised and relied on exit() to never run the
  // teardown on the paths that fail before it is assigned
  tr=nullptr;
  page_ready=0;
  memset(&og,0,sizeof(og));
  initial_gp=-1;
  initial_page_gp=-1;
  // libogg hands serial numbers back as long and takes them as int
  // NOLINTNEXTLINE(bugprone-narrowing-conversions)
  ogg_stream_init(&tp,serialno);
}

th_rehuff_ctx::~th_rehuff_ctx(){
  ogg_stream_clear(&to);
  ogg_stream_clear(&tp);
  th_info_clear(&ti);
  th_comment_clear(&tc);
  th_setup_free(ts);
  th_recode_free(tr);
}

// the page the recoder handed us points into its own buffers, which the next
// call trashes, so keep our own copy and repoint the page at it
static void th_rehuff_copy_page_data(th_rehuff_ctx *_ctx){
  auto header_len=static_cast<size_t>(_ctx->og.header_len);
  auto body_len=static_cast<size_t>(_ctx->og.body_len);
  if(_ctx->page_data.size()<header_len+body_len){
    _ctx->page_data.resize(header_len+body_len);
  }
  memcpy(_ctx->page_data.data(),_ctx->og.header,header_len);
  memcpy(_ctx->page_data.data()+header_len,_ctx->og.body,body_len);
  _ctx->og.header=_ctx->page_data.data();
  _ctx->og.body=_ctx->page_data.data()+header_len;
}

static int th_rehuff_pagein0(th_rehuff_ctx *_ctx,ogg_page *_og){
  if(_ctx->processing_headers||_ctx->initial_page_gp==-1){
    _ctx->initial_page_gp=ogg_page_granulepos(_og);
  }
  return ogg_stream_pagein(&_ctx->to,_og);
}

static int th_rehuff_pagein1(th_rehuff_ctx *_ctx,ogg_page *_og){
  ogg_packet op;
  int        ret;
  ret=ogg_stream_pagein(&_ctx->to,_og);
  // a mismatched serial number just means the page is not ours
  if(ret<0)return 0;
  /*Recode all the packets available.*/
  while(ogg_stream_packetout(&_ctx->to,&op)>0){
    int err;
    if(!th_packet_isheader(&op)){
      ogg_packet oq;
      err=th_recode_packet_rewrite(_ctx->tr,&op,&oq);
      if(err<0){
        ret=err;
        break;
      }
      ogg_stream_packetin(&_ctx->tp,&oq);
    }
  }
  /*TODO: Also flush packets after a certain elapsed time.*/
  if(!_ctx->page_ready){
    _ctx->page_ready=ogg_stream_pageout(&_ctx->tp,&_ctx->og)>0;
    if(_ctx->page_ready)th_rehuff_copy_page_data(_ctx);
  }
  return ret;
}

static double th_rehuff_pagetime(th_rehuff_ctx *_ctx,int _flush){
  if(!_ctx->page_ready){
    if(!_flush)return -2;
    _ctx->page_ready=ogg_stream_flush(&_ctx->tp,&_ctx->og)>0;
    if(_ctx->page_ready)th_rehuff_copy_page_data(_ctx);
    else return -2;
  }
  return th_granule_time(_ctx->tr,ogg_page_granulepos(&_ctx->og));
}

static size_t th_rehuff_writepage(th_rehuff_ctx *_ctx,FILE *_out){
  size_t ret;
  ret=fwrite(_ctx->og.header,1,_ctx->og.header_len,_out)+
   fwrite(_ctx->og.body,1,_ctx->og.body_len,_out);
  _ctx->page_ready=ogg_stream_pageout(&_ctx->tp,&_ctx->og)>0;
  if(_ctx->page_ready)th_rehuff_copy_page_data(_ctx);
  return ret;
}

/*A page held for later, with the bytes it points into.*/
struct queued_page{
  ogg_page                   page;
  std::vector<unsigned char> data;
};

struct passthrough_ctx{
  /*Samples per second, used to turn a granule position into a time.
    Zero for a codec we do not know, whose pages are forwarded in input
     order instead.*/
  long              rate;
  long              serialno;
  /*Oldest first. A deque keeps the elements put, which matters because each
     page points into the bytes stored next to it.*/
  std::deque<queued_page> pages;

  passthrough_ctx(long _rate,long _serialno);
  passthrough_ctx(const passthrough_ctx &)=delete;
  passthrough_ctx &operator=(const passthrough_ctx &)=delete;
};

static int passthrough_queuepage(passthrough_ctx *_ctx,ogg_page *_og);

passthrough_ctx::passthrough_ctx(long _rate,long _serialno){
  rate=_rate;
  serialno=_serialno;
}

static int passthrough_queuepage(passthrough_ctx *_ctx,ogg_page *_og){
  /*Only queue pages that belong to our stream.*/
  if(ogg_page_serialno(_og)!=_ctx->serialno)return 0;
  /*The page data gets trampled when the next page is read from the stream, so
     make a copy of it.*/
  _ctx->pages.emplace_back();
  queued_page &oq=_ctx->pages.back();
  oq.page=*_og;
  oq.data.resize(static_cast<size_t>(_og->header_len)+static_cast<size_t>(_og->body_len));
  memcpy(oq.data.data(),_og->header,static_cast<size_t>(_og->header_len));
  memcpy(oq.data.data()+_og->header_len,_og->body,static_cast<size_t>(_og->body_len));
  // repoint the page at our copy, now that the copy has a home
  oq.page.header=oq.data.data();
  oq.page.body=oq.data.data()+_og->header_len;
  return 1;
}

// upstream asked libvorbis for this through a vorbis_dsp_state that
// vorbis_analysis_init had refused to initialise. all it ever computed was the
// granule position over the sample rate, so compute it here, with the same
// handling of a granule position that overflowed into the sign bit.
static double passthrough_pagetime(passthrough_ctx *_ctx,int _flush){
  ogg_int64_t granulepos;
  if(_ctx->pages.empty())return -2;
  // an unknown codec gives us no way to turn a granule position into a time,
  // so its pages go out as they arrive, which keeps them where the input had
  // them
  if(_ctx->rate<=0)return -1;
  granulepos=ogg_page_granulepos(&_ctx->pages.front().page);
  if(granulepos==-1)return -1;
  // NOLINTNEXTLINE(bugprone-narrowing-conversions) a time is a double
  if(granulepos>=0)return static_cast<double>(granulepos)/_ctx->rate;
      ogg_int64_t granuleoff=0xffffffff;
    granuleoff<<=31;
    granuleoff|=0x7ffffffff;
    // NOLINTNEXTLINE(bugprone-narrowing-conversions) a time is a double
    return (static_cast<double>(granulepos)+2+granuleoff+granuleoff)/_ctx->rate;
 
}

static size_t passthrough_writepage(passthrough_ctx *_ctx,FILE *_out){
  size_t ret;
  const queued_page &oq=_ctx->pages.front();
  ret=fwrite(oq.data.data(),1,oq.data.size(),_out);
  _ctx->pages.pop_front();
  return ret;
}

using stream_pagein_func = int    (*)(void *_stream,ogg_page *_og);
using stream_pagetime_func = double (*)(void *_stream,int _flush);
using stream_writepage_func = size_t (*)(void *_stream,FILE *_out);
using stream_ctx_vtbl = struct stream_ctx_vtbl;
using stream_ctx = struct stream_ctx;

struct stream_ctx_vtbl{
  stream_pagein_func    pagein;
  stream_pagetime_func  pagetime;
  stream_writepage_func writepage;
  /*Whether this stream can produce a page time, and so takes part in choosing
     which stream to write next. A forwarded stream of an unknown codec cannot,
     and must not be waited for.*/
  int                   timed;
};

struct stream_ctx{
  const stream_ctx_vtbl *vtbl;
  void                  *ctx;
};

// the contexts are held by pointer so that growing a list never moves them:
// every stream_ctx keeps a raw pointer to one
using rehuff_list = std::vector<std::unique_ptr<th_rehuff_ctx>>;
using passthrough_list = std::vector<std::unique_ptr<passthrough_ctx>>;
using stream_list = std::vector<stream_ctx>;

static void write_pages(stream_list &_sos,int _flush,FILE *_out){
  double min_time;
  int    min_si;
  int    nready;
  int    ntimed;
  int    si;
  const int _nsos=static_cast<int>(_sos.size());
  ntimed=static_cast<int>(std::count_if(_sos.begin(),_sos.end(),
   [](const stream_ctx &_so){return _so.vtbl->timed!=0;}));
  for(;;){
    min_time=DBL_MAX;
    min_si=-1;
    nready=0;
    for(si=0;si<_nsos;si++){
      double time;
      /*Write out any header pages.
        Technically checking for time!=0 is not a reliable check if a page is
         not a header page, but because we process pages in the order they
         appear in the input, in this case it works out even if the check
         fails.*/
      for(;;){
        time=(*_sos[si].vtbl->pagetime)(_sos[si].ctx,_flush);
        /*Write any header or intermediate pages immediately.*/
        if(time!=0&&time!=-1)break;
        (*_sos[si].vtbl->writepage)(_sos[si].ctx,_out);
      }
      if(time>0){
        if(time<min_time){
          min_time=time;
          min_si=si;
        }
        nready++;
      }
    }
    /*If everyone has a data page, or we are flushing the last pages and
       there's at least one, write out the earliest.
      With no timed stream nothing is ready: min_si is still -1.*/
    if(nready>0&&(nready==ntimed||_flush)){
      (*_sos[min_si].vtbl->writepage)(_sos[min_si].ctx,_out);
    }
    else break;
  }
}

// casting the real functions to the vtbl signature is undefined behaviour, and
// -fsanitize=function reports it on every call, so each entry gets an adapter
static int th_rehuff_pagein0_vt(void *_ctx,ogg_page *_og){
  return th_rehuff_pagein0(static_cast<th_rehuff_ctx *>(_ctx),_og);
}

static int th_rehuff_pagein1_vt(void *_ctx,ogg_page *_og){
  return th_rehuff_pagein1(static_cast<th_rehuff_ctx *>(_ctx),_og);
}

static double th_rehuff_pagetime_vt(void *_ctx,int _flush){
  return th_rehuff_pagetime(static_cast<th_rehuff_ctx *>(_ctx),_flush);
}

static size_t th_rehuff_writepage_vt(void *_ctx,FILE *_out){
  return th_rehuff_writepage(static_cast<th_rehuff_ctx *>(_ctx),_out);
}

static int passthrough_queuepage_vt(void *_ctx,ogg_page *_og){
  return passthrough_queuepage(static_cast<passthrough_ctx *>(_ctx),_og);
}

static double passthrough_pagetime_vt(void *_ctx,int _flush){
  return passthrough_pagetime(static_cast<passthrough_ctx *>(_ctx),_flush);
}

static size_t passthrough_writepage_vt(void *_ctx,FILE *_out){
  return passthrough_writepage(static_cast<passthrough_ctx *>(_ctx),_out);
}

static const stream_ctx_vtbl TH_REHUFF0_VTBL={
  .pagein=th_rehuff_pagein0_vt,
  .pagetime=nullptr,
  .writepage=nullptr,
  .timed=1
};

static const stream_ctx_vtbl TH_REHUFF1_VTBL={
  .pagein=th_rehuff_pagein1_vt,
  .pagetime=th_rehuff_pagetime_vt,
  .writepage=th_rehuff_writepage_vt,
  .timed=1
};

static const stream_ctx_vtbl PASSTHROUGH_VTBL={
  .pagein=passthrough_queuepage_vt,
  .pagetime=passthrough_pagetime_vt,
  .writepage=passthrough_writepage_vt,
  .timed=1
};

/*A stream we cannot time. Same queue, but its pages are written as soon as they
   arrive and it never holds up the streams we can time.*/
static const stream_ctx_vtbl FORWARD_VTBL={
  .pagein=passthrough_queuepage_vt,
  .pagetime=passthrough_pagetime_vt,
  .writepage=passthrough_writepage_vt,
  .timed=0
};

static void stream_ctx_add(stream_list &_sos,const stream_ctx_vtbl *_vtbl,
 void *_ctx){
  _sos.push_back(stream_ctx{.vtbl=_vtbl,.ctx=_ctx});
}




/*Grab some more compressed bitstream and sync it for page extraction.*/
size_t buffer_data(FILE *_fin,ogg_sync_state *_oy){
  char   *buf;
  size_t  bytes;
  buf=ogg_sync_buffer(_oy,4096);
  bytes=fread(buf,1,4096,_fin);
  ogg_sync_wrote(_oy,static_cast<long>(bytes));
  return bytes;
}

/*Push a page into the appropriate steam.*/
// returns the first failure reported by a stream, zero if every stream was
// happy or the page belonged to none of them
static int queue_page(stream_list &_sos,ogg_page *_og){
  int    ret;
  size_t si;
  ret=0;
  /*This can be done blindly; a stream won't accept a page that doesn't belong
     to it.*/
  // upstream stopped at the first stream whose pagein returned zero, but zero
  // means "took it" for a theora stream and "not mine" for a queued one, so a
  // queued stream sitting before another one swallowed the dispatch and the
  // streams after it lost every page
  for(si=0;si<_sos.size();si++){
    int err;
    err=(*_sos[si].vtbl->pagein)(_sos[si].ctx,_og);
    if(err<0&&ret==0)ret=err;
  }
  return ret;
}

static void oc_process_bos0(std::FILE *_log,ogg_page *_og,
 rehuff_list &_rehuffs,stream_list &_sos){
  ogg_stream_state  test;
  ogg_packet        op;
  th_info           ti;
  int               theorap;
  ogg_stream_init(&test,ogg_page_serialno(_og));
  ogg_stream_pagein(&test,_og);
  /*If we don't get a packet back, something is wrong.*/
  if(!ogg_stream_packetpeek(&test,&op)){
    oc_logf(_log,
     "Warning: BOS page encountered without a complete packet.\n");
    ogg_stream_clear(&test);
    return;
  }
  /*Identify the codec: try Theora.*/
  th_info_init(&ti);
  theorap=th_decode_headerin(&ti,nullptr,nullptr,&op);
  if(theorap>=0){
    /*It is Theora.*/
    _rehuffs.push_back(std::make_unique<th_rehuff_ctx>(&test,&ti,theorap));
    th_rehuff_ctx *rehuff=_rehuffs.back().get();
    /*Advance past the successfully processed header.*/
    ogg_stream_packetout(&rehuff->to,nullptr);
    stream_ctx_add(_sos,&TH_REHUFF0_VTBL,rehuff);
  }
  else{
    /*Whatever it is, we don't care about it.*/
    th_info_clear(&ti);
    ogg_stream_clear(&test);
  }
}

/*The sample rate carried by a Vorbis identification header, or 0 if the packet
   is not one.
  This is the only thing the passthrough ever needed out of libvorbis: it turns
   a granule position into a time, and the rate is all that takes. The reads and
   the checks mirror _vorbis_unpack_info(), down to using oggpack so the bit
   order is libvorbis's own.*/
static long vorbis_id_header_rate(const ogg_packet *_op){
  oggpack_buffer opb;
  char           magic[6];
  long           packtype;
  long           rate;
  long           channels;
  int            bs0;
  int            bs1;
  int            i;
  /*An identification header is only ever the first packet of its stream.*/
  if(!_op->b_o_s)return 0;
  /*oggpack counts bytes in an int, and this header is 30 of them.*/
  if(_op->bytes<0||_op->bytes>INT_MAX)return 0;
  oggpack_readinit(&opb,_op->packet,static_cast<int>(_op->bytes));
  packtype=oggpack_read(&opb,8);
  for(i=0;i<6;i++)magic[i]=static_cast<char>(oggpack_read(&opb,8));
  if(packtype!=0x01||memcmp(magic,"vorbis",6)!=0)return 0;
  /*Version, which has to be zero.*/
  if(oggpack_read(&opb,32)!=0)return 0;
  channels=oggpack_read(&opb,8);
  rate=oggpack_read(&opb,32);
  /*Bitrate upper, nominal and lower, none of which we need.*/
  oggpack_read(&opb,32);
  oggpack_read(&opb,32);
  oggpack_read(&opb,32);
  bs0=static_cast<int>(oggpack_read(&opb,4));
  bs1=static_cast<int>(oggpack_read(&opb,4));
  if(bs0<0||bs1<0)return 0;
  if(rate<1||channels<1)return 0;
  if(1<<bs0<64||bs1<bs0||1<<bs1>8192)return 0;
  /*The framing bit, which also catches a packet that ended early.*/
  if(oggpack_read(&opb,1)!=1)return 0;
  return rate;
}

static void oc_process_bos1(std::FILE *_log,ogg_page *_og,
 rehuff_list &_rehuffs,passthrough_list &_passthroughs,stream_list &_sos){
  ogg_stream_state    test;
  ogg_packet          op;
  th_info             ti;
  int                 theorap;
  size_t              ri;
  ogg_stream_init(&test,ogg_page_serialno(_og));
  ogg_stream_pagein(&test,_og);
  /*If we don't get a packet back, something is wrong.*/
  if(!ogg_stream_packetpeek(&test,&op)){
    ogg_stream_clear(&test);
    return;
  }
  /*Identify the codec: try Theora.*/
  th_info_init(&ti);
  theorap=th_decode_headerin(&ti,nullptr,nullptr,&op);
  if(theorap>=0){
    th_rehuff_ctx *rehuff;
    // the index is used after the loop, which find_if would only give back
    // through a distance()
    for(ri=0;ri<_rehuffs.size();ri++){
      // cppcheck-suppress useStlAlgorithm
      if(_rehuffs[ri]->serialno==test.serialno)break;
    }
    if(ri>=_rehuffs.size()){
      oc_logf(_log,"Error: Stream headers changed after first pass.\n");
      ogg_stream_clear(&test);
      return;
    }
    rehuff=_rehuffs[ri].get();
    if(!rehuff->page_ready){
      ogg_packet hop;
      ogg_stream_clear(&rehuff->to);
      // see the th_rehuff_ctx constructor
      // NOLINTNEXTLINE(bugprone-narrowing-conversions)
      ogg_stream_init(&rehuff->to,rehuff->serialno);
      th_recode_flushheader(rehuff->tr,&rehuff->tc,&hop);
      ogg_stream_packetin(&rehuff->tp,&hop);
      ogg_stream_pageout(&rehuff->tp,&rehuff->og);
      th_rehuff_copy_page_data(rehuff);
      rehuff->page_ready=1;
      // added here, on its own bos page, so the output keeps the input's bos
      // order. a skeleton stream in particular has to stay the first one.
      stream_ctx_add(_sos,&TH_REHUFF1_VTBL,rehuff);
    }
  }
  else{
    long rate;
    rate=vorbis_id_header_rate(&op);
    if(rate>0){
      _passthroughs.push_back(
       std::make_unique<passthrough_ctx>(rate,test.serialno));
      passthrough_ctx *passthrough=_passthroughs.back().get();
      stream_ctx_add(_sos,&PASSTHROUGH_VTBL,passthrough);
      passthrough_queuepage(passthrough,_og);
    }
    else{
      /*Not a codec we know. We cannot re-time its pages, but dropping the
         stream would lose data, so forward it untouched.*/
      oc_logf(_log,"Forwarding unknown stream with serialno 0x%08lX\n",
       test.serialno);
      _passthroughs.push_back(
       std::make_unique<passthrough_ctx>(0,test.serialno));
      passthrough_ctx *forward=_passthroughs.back().get();
      stream_ctx_add(_sos,&FORWARD_VTBL,forward);
      passthrough_queuepage(forward,_og);
    }
  }
  ogg_stream_clear(&test);
}



namespace rehuff_theora{

const char *version() noexcept{
  return REHUFF_THEORA_VERSION;
}

Status recompress(std::FILE *infile,std::FILE *outfile,const Options &_opts){
  rehuff_list         rehuffs;
  passthrough_list    passthroughs;
  stream_list         sos;
  ogg_sync_state      oy;
  ogg_sync_state      oz;
  ogg_page            og;
  ogg_page            og0;
  ogg_page            og1;
  ogg_packet          op;
  fpos_t              chain_start;
  int                 have_bos0;
  int                 have_bos1;
  int                 done;
  int                 ret;
  size_t              ri;
  std::FILE *statsout=_opts.stats_out;
  std::FILE *_log=_opts.log_out;
  Status status=Status::ok;
  if(fseek(infile,0,SEEK_END)==-1||fseek(infile,0,SEEK_SET)==-1){
    oc_logf(_log,"Cannot seek on input file.\n");
    return Status::input_not_seekable;
  }
  /*Start up Ogg stream synchronization layer.*/
  ogg_sync_init(&oy);
  ogg_sync_init(&oz);
  have_bos0=0;
  have_bos1=0;
  /*Loop over the links of a chained file.*/
  do{
    fgetpos(infile,&chain_start);
    /*Parse the headers.*/
    sos.clear();
    rehuffs.clear();
    /*Only interested Theora streams.
      All others are ignored.*/
    for(done=0;!done;){
      /*We have a BOS page encountered during a previous chain segment.*/
      if(have_bos0){
        oc_process_bos0(_log,&og0,rehuffs,sos);
        have_bos0=0;
      }
      else{
        if(!buffer_data(infile,&oy))break;
        while(ogg_sync_pageout(&oy,&og)>0){
          /*Is this a mandated initial header? If not, stop parsing.*/
          if(!ogg_page_bos(&og)){
            /*Don't leak the page; get it into the appropriate stream.*/
            queue_page(sos,&og);
            done=1;
            break;
          }
          oc_process_bos0(_log,&og,rehuffs,sos);
        }
      }
    }
    for(;;){
      /*Try to read in any available headers for any streams.*/
      for(ri=0;ri<rehuffs.size();ri++){
        while(rehuffs[ri]->processing_headers){
          /*We're expecting more header packets.*/
          ret=ogg_stream_packetpeek(&rehuffs[ri]->to,&op);
          /*We're ignoring any gaps.
            If it's a problem, we'll find it soon enough.*/
          if(ret<0)continue;
          /*No packet -> stop.*/
          if(!ret)break;
          rehuffs[ri]->processing_headers=th_decode_headerin(&rehuffs[ri]->ti,
           &rehuffs[ri]->tc,&rehuffs[ri]->ts,&op);
          if(rehuffs[ri]->processing_headers<0){
            oc_logf(_log,
             "Error parsing Theora stream headers; corrupt stream?\n");
            ogg_sync_clear(&oy);
            ogg_sync_clear(&oz);
            return Status::headers_unparseable;
          }
          if(rehuffs[ri]->processing_headers>0){
            /*Advance past the successfully processed header.*/
            ogg_stream_packetout(&rehuffs[ri]->to,nullptr);
          }
        }
      }
      /*If all Theora streams have all their header packets, stop now so we
         don't fail if there aren't enough pages in a short stream.*/
      // cppcheck-suppress useStlAlgorithm ; the index is used after the loop
      for(ri=0;ri<rehuffs.size();ri++)if(rehuffs[ri]->processing_headers)break;
      if(ri>=rehuffs.size())break;
      /*The header pages/packets will arrive before anything else we care about,
         or the stream is not obeying spec.
        We never add more than _one_ page without checking for packets to
         output to make sure that processing_headers gets set to 0 as soon as
         we hit the first data page with a completed packet.
        This is needed to compute the granule position of the first packet
         correctly below.*/
      /*Demux into the appropriate stream.*/
      if(ogg_sync_pageout(&oy,&og)>0)queue_page(sos,&og);
      else{
        /*Someone needs more data.*/
        if(!buffer_data(infile,&oy)){
          oc_logf(_log,"End of file while searching for codec headers.\n");
          ogg_sync_clear(&oy);
          ogg_sync_clear(&oz);
          return Status::headers_truncated;
        }
      }
    }
    /*And now we have it all.
      Initialize recoders.*/
    for(ri=0;ri<rehuffs.size();ri++){
      rehuffs[ri]->tr=th_recode_alloc(&rehuffs[ri]->ti,rehuffs[ri]->ts);
      oc_logf(_log,"Ogg logical stream %lx is Theora %dx%d %.02f fps video\n"
       "Encoded frame content is %dx%d with %dx%d offset\n",
       rehuffs[ri]->to.serialno,
       rehuffs[ri]->ti.frame_width,rehuffs[ri]->ti.frame_height,
       static_cast<double>(rehuffs[ri]->ti.fps_numerator)/rehuffs[ri]->ti.fps_denominator,
       rehuffs[ri]->ti.pic_width,rehuffs[ri]->ti.pic_height,
       rehuffs[ri]->ti.pic_x,rehuffs[ri]->ti.pic_y);
    }
    /*Queue any remaining pages from data we buffered but that did not contain
       headers.*/
    while(ogg_sync_pageout(&oy,&og)>0)queue_page(sos,&og);
    /*On to the main decode loop.*/
    for(;;){
      /*Process all the packets from all the Theora streams.*/
      for(ri=0;ri<rehuffs.size();ri++){
        /*Figure out the granule position to use for the first packet.
          We'll need to set this when we re-code the stream so that the
           resulting packets can be repaginated.*/
        if(rehuffs[ri]->initial_gp==-1){
          ogg_packet ops[255];
          int        nop;
          // packetout hands back pointers into the sync buffer, which the next
          // call invalidates, so the payloads have to be owned here
          std::vector<std::vector<unsigned char>> payloads;
          payloads.reserve(255);
          /*We can have at most 255 packets on the first data page.*/
          for(nop=0;nop<255;){
            if(ogg_stream_packetout(&rehuffs[ri]->to,ops+nop)<=0)break;
            payloads.emplace_back(ops[nop].packet,
             ops[nop].packet+ops[nop].bytes);
            // data() must stay dereferenceable even for a zero byte packet
            payloads.back().reserve(1);
            ops[nop].packet=payloads.back().data();
            if(th_packet_isheader(ops+nop)){
              oc_logf(_log,"Error: Headers appeared after data packets "
               "began in Theora stream 0x%08lX.\n",rehuffs[ri]->serialno);
              ogg_sync_clear(&oy);
              ogg_sync_clear(&oz);
              return Status::headers_after_data;
            }
            if(ops[nop++].granulepos!=-1)break;
          }
          /*We found at least one packet, so we got a data page where packets
             ended for this stream (which we should have, since we know the
             headers ended).*/
          if(nop>0){
            ogg_int64_t frameno;
            ogg_int64_t keyframeno;
            int         kgs;
            int         opi;
            /*We _should_ have seen a valid page gp; if not report an error.*/
            if(rehuffs[ri]->initial_page_gp==-1){
              oc_logf(_log,"Error: No granule position set on first page "
               "with completed data packets in\nstream 0x%08lX.\n",
               rehuffs[ri]->serialno);
              ogg_sync_clear(&oy);
              ogg_sync_clear(&oz);
              return Status::granulepos_missing;
            }
            /*It _should_ match the first valid packet gp; if not report an
               error.
              This is just a sanity check in case someone modifies this code.
              It should be impossible to trigger.*/
            if(ops[nop-1].granulepos!=rehuffs[ri]->initial_page_gp){
              oc_logf(_log,"Error: Initial page granule position mismatch "
               "in stream 0x%08lX.\n",rehuffs[ri]->serialno);
              ogg_sync_clear(&oy);
              ogg_sync_clear(&oz);
              return Status::granulepos_mismatch;
            }
            kgs=rehuffs[ri]->ti.keyframe_granule_shift;
            /*Get the keyframe pointer from this gp.*/
            keyframeno=ops[nop-1].granulepos>>kgs;
            /*Get the frame number of the _first_ packet in the page from the
               gp of the last one.*/
            frameno=keyframeno-(nop-1)+(ops[nop-1].granulepos&(1<<kgs)-1);
            /*If the keyframe pointer in the first gp points somewhere in the
               interior of the first page, we need a new keyframe pointer.*/
            if(frameno<keyframeno){
              /*If the first packet on the page was a keyframe, use that.*/
              if(th_packet_iskeyframe(ops+0)>0)keyframeno=frameno;
              /*Otherwise the keyframe was cut somewhere in the past, and we
                 don't know where; make up a value to use.*/
              else keyframeno=frameno-1;
            }
            rehuffs[ri]->initial_gp=(keyframeno<<kgs)+frameno-keyframeno;
            /*Set the initial gp on the recoder now so it will match in the
               second pass.*/
            th_recode_ctl(rehuffs[ri]->tr,TH_DECCTL_SET_GRANPOS,
             &rehuffs[ri]->initial_gp,sizeof(rehuffs[ri]->initial_gp));
            /*And submit all the packets we have ready.*/
            for(opi=0;opi<nop;opi++){
              th_recode_packetin(rehuffs[ri]->tr,ops+opi,nullptr);
            }
          }
        }
        /*Otherwise process packets one at a time like normal.*/
        while(ogg_stream_packetout(&rehuffs[ri]->to,&op)>0){
          th_recode_packetin(rehuffs[ri]->tr,&op,nullptr);
        }
      }
      if(!buffer_data(infile,&oy))break;
      while(ogg_sync_pageout(&oy,&og)>0){
        /*Stop if we encounter a new chain segment.*/
        if(ogg_page_bos(&og)){
          /*Save the page for the next chain segment to use.*/
          memcpy(&og0,&og,sizeof(og0));
          have_bos0=1;
          break;
        }
        queue_page(sos,&og);
      }
      if(have_bos0)break;
    }
    /*Decode of this chain segment complete.*/
    for(ri=0;ri<rehuffs.size();ri++){
      th_huff_code       codes[TH_NHUFFMAN_TABLES][TH_NDCT_TOKENS];
      th_huff_code       cluster_codes[16][NTOKENS_MAX];
      int                cluster_centers[16];
      oc_frame_tok_hist *tok_hists;
      long               ntok_hists;
      std::vector<oc_tok_vec> dc_vecs;
      std::vector<oc_tok_vec> ac_vecs;
      int                converged;
      long               nvecs;
      long               fi;
      int                pli;
      int                hgi;
      int                ci;
      /*Get the token statistics for all the frames.*/
      th_recode_ctl(rehuffs[ri]->tr,TH_RECCTL_GET_TOK_NSTATS,
       &ntok_hists,sizeof(ntok_hists));
      // the ctl writes a pointer into tok_hists, so its own size is the right
      // one to hand over
      // NOLINTBEGIN(bugprone-sizeof-expression,bugprone-multi-level-implicit-pointer-conversion)
      th_recode_ctl(rehuffs[ri]->tr,TH_RECCTL_GET_TOK_STATS,
       &tok_hists,sizeof(tok_hists));
      // NOLINTEND(bugprone-sizeof-expression,bugprone-multi-level-implicit-pointer-conversion)
      /*If the user requested output statistics, write some.*/
      if(statsout!=nullptr)for(fi=0;fi<ntok_hists;fi++){
        for(pli=0;pli<2;pli++){
          for(hgi=0;hgi<5;hgi++){
            for(ci=0;ci<TH_NDCT_TOKENS;ci++){
              fprintf(statsout,"%i%c",tok_hists[fi].tok_hist[pli][hgi][ci],
               // NOLINTNEXTLINE(readability-avoid-nested-conditional-operator)
               ci+1<TH_NDCT_TOKENS?' ':hgi+1<5?'\t':'\n');
            }
          }
        }
      }
      nvecs=tok_vecs_init(dc_vecs,ac_vecs,tok_hists,ntok_hists);
      tok_vecs_fpc(_log,dc_vecs.data(),nvecs,NDC_TOKENS,cluster_centers);
      do{
        tok_vecs_kmeans(_log,dc_vecs.data(),nvecs,NDC_TOKENS,cluster_codes,
         &converged);
      }
      while(!converged);
      for(ci=0;ci<16;ci++)memcpy(codes[ci],cluster_codes[ci],sizeof(codes[ci]));
      tok_vecs_fpc(_log,ac_vecs.data(),nvecs,NAC_TOKENS,cluster_centers);
      do{
        tok_vecs_kmeans(_log,ac_vecs.data(),nvecs,NAC_TOKENS,cluster_codes,
         &converged);
      }
      while(!converged);
      // NOLINTBEGIN(bugprone-implicit-widening-of-multiplication-result)
      for(ci=0;ci<16;ci++){
        memcpy(codes[ci+16],cluster_codes[ci]+TH_NDCT_TOKENS*0,
         sizeof(codes[ci+16]));
        memcpy(codes[ci+32],cluster_codes[ci]+TH_NDCT_TOKENS*1,
         sizeof(codes[ci+32]));
        memcpy(codes[ci+48],cluster_codes[ci]+TH_NDCT_TOKENS*2,
         sizeof(codes[ci+48]));
        memcpy(codes[ci+64],cluster_codes[ci]+TH_NDCT_TOKENS*3,
         sizeof(codes[ci+64]));
      }
      // NOLINTEND(bugprone-implicit-widening-of-multiplication-result)
      if(_opts.dump_tables)huff_codes_print(_log,"CODES",codes);
      th_recode_ctl(rehuffs[ri]->tr,TH_ENCCTL_SET_HUFFMAN_CODES,
       codes,sizeof(codes));
      th_recode_ctl(rehuffs[ri]->tr,TH_DECCTL_SET_GRANPOS,
       &rehuffs[ri]->initial_gp,sizeof(rehuffs[ri]->initial_gp));
    }
    /*Now read the chain segment a second time and rewrite the packets.*/
    fsetpos(infile,&chain_start);
    /*Parse the headers.*/
    sos.clear();
    passthroughs.clear();
    /*Only interested in Theora streams.
      Vorbis streams are passed through.
      All others are ignored, since we don't know how to re-mux them.*/
    for(done=0;!done;){
      /*We have a BOS page encountered during a previous chain segment.*/
      if(have_bos1){
        oc_process_bos1(_log,&og1,rehuffs,passthroughs,sos);
        have_bos1=0;
      }
      else{
        if(!buffer_data(infile,&oz))break;
        while(ogg_sync_pageout(&oz,&og)>0){
          /*Is this a mandated initial header? If not, stop parsing.*/
          if(!ogg_page_bos(&og)){
            done=1;
            break;
          }
          oc_process_bos1(_log,&og,rehuffs,passthroughs,sos);
        }
      }
      /*Write the new BOS page.*/
      write_pages(sos,0,outfile);
    }
    /*Queue up the remaining of the Theora headers.*/
    for(ri=0;ri<rehuffs.size();ri++){
      ogg_packet hop;
      while(th_recode_flushheader(rehuffs[ri]->tr,&rehuffs[ri]->tc,&hop)>0){
        ogg_stream_packetin(&rehuffs[ri]->tp,&hop);
      }
    }
    /*Flush the new Theora headers.
      The rest of the streams will write theirs out as they come to them.*/
    write_pages(sos,1,outfile);
    /*Don't leak the page that stopped BOS parsing; get it into the
       appropriate stream.
      Only when one did: at the end of the file og is still the last BOS page,
       pointing into sync memory that buffer_data has since freed.*/
    if(done&&queue_page(sos,&og)<0){
      oc_logf(_log,"Error: Could not re-encode a frame; the output would be "
       "truncated.\n");
      ogg_sync_clear(&oy);
      ogg_sync_clear(&oz);
      return Status::recode_failed;
    }
    /*Main re-coding loop.*/
    // drain before refilling. upstream refilled first and broke out of the
    // loop the moment the read came back empty, which threw away every page
    // still sitting in the sync buffer. that only bites when the whole rest of
    // the file already fits in one read, so small files lost all their data
    // pages and came out as headers alone.
    for(;;){
      while(ogg_sync_pageout(&oz,&og)>0){
        /*Stop if we encounter a new chain segment.*/
        if(ogg_page_bos(&og)){
          /*Save the page for the next chain segment to use.*/
          memcpy(&og1,&og,sizeof(og1));
          have_bos1=1;
          break;
        }
                  // upstream discarded this, so a frame the recoder rejected silently
          // cut the stream short and still exited zero
          if(queue_page(sos,&og)<0){
            oc_logf(_log,"Error: Could not re-encode a frame; the output would "
             "be truncated.\n");
            ogg_sync_clear(&oy);
            ogg_sync_clear(&oz);
            return Status::recode_failed;
          }
          write_pages(sos,0,outfile);
       
      }
      if(have_bos1)break;
      if(!buffer_data(infile,&oz))break;
    }
    /*Flush out any remaining pages.*/
    write_pages(sos,1,outfile);
    /*Tear down the structures for this chain segment.*/
    rehuffs.clear();
    passthroughs.clear();
  }
  while(have_bos0||!(feof(infile)||ferror(infile)));
  ogg_sync_clear(&oy);
  ogg_sync_clear(&oz);
  return status;
}

}
