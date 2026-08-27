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

  function: summarises the video a player would show, so a caller can tell
   whether a rewrite changed it.

 ********************************************************************/

#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <memory>
#include <vector>
#include "rehuff_theora.hpp"
#include "theora/theoradec.h"

namespace{

/*FNV-1a. The question is "did these two files decode to the same pictures",
   not "can someone craft a collision", so a cheap 64 bit hash is the right
   tool.*/
const unsigned long long OC_FNV_OFFSET=1469598103934665603ULL;
const unsigned long long OC_FNV_PRIME=1099511628211ULL;

void hash_bytes(unsigned long long &_h,const void *_data,size_t _len){
  const unsigned char *p;
  size_t               i;
  p=static_cast<const unsigned char *>(_data);
  for(i=0;i<_len;i++){
    _h^=p[i];
    _h*=OC_FNV_PRIME;
  }
}

void hash_u32(unsigned long long &_h,unsigned long _v){
  unsigned char b[4];
  b[0]=static_cast<unsigned char>(_v&0xFF);
  b[1]=static_cast<unsigned char>(_v>>8&0xFF);
  b[2]=static_cast<unsigned char>(_v>>16&0xFF);
  b[3]=static_cast<unsigned char>(_v>>24&0xFF);
  hash_bytes(_h,b,sizeof(b));
}

/*One Theora stream being decoded.*/
struct decode_stream{
  ogg_stream_state os;
  th_info          ti;
  th_comment       tc;
  th_setup_info   *ts;
  th_dec_ctx      *td;
  /*Positive while th_decode_headerin still wants header packets.*/
  int              processing_headers;
  long             serialno;

  decode_stream(const ogg_stream_state *_os,const th_info *_ti,int _headers);
  ~decode_stream();
  decode_stream(const decode_stream &)=delete;
  decode_stream &operator=(const decode_stream &)=delete;
};

decode_stream::decode_stream(const ogg_stream_state *_os,const th_info *_ti,
 int _headers){
  memcpy(&os,_os,sizeof(os));
  memcpy(&ti,_ti,sizeof(ti));
  serialno=_os->serialno;
  processing_headers=_headers;
  th_comment_init(&tc);
  ts=nullptr;
  td=nullptr;
}

decode_stream::~decode_stream(){
  ogg_stream_clear(&os);
  th_info_clear(&ti);
  th_comment_clear(&tc);
  th_setup_free(ts);
  th_decode_free(td);
}

using decode_list=std::vector<std::unique_ptr<decode_stream>>;

size_t fill_sync(std::FILE *_fin,ogg_sync_state *_oy){
  char   *buf;
  size_t  bytes;
  buf=ogg_sync_buffer(_oy,4096);
  bytes=fread(buf,1,4096,_fin);
  ogg_sync_wrote(_oy,static_cast<long>(bytes));
  return bytes;
}

/*Folds one decoded frame into the digest, cropping to the region a player
   actually shows.
  th_decode_ycbcr_out flips the buffer so row zero is the top, and th_info's
   pic_y is already an offset from the top, so the two agree. Leaving this crop
   out is exactly why dump_video calls a file whose pic_y was rewritten
   unchanged.*/
void hash_picture(unsigned long long &_h,const th_ycbcr_buffer _ycbcr,
 const th_info *_ti){
  int pli;
  for(pli=0;pli<3;pli++){
    long x0;
    long xf;
    long y0;
    long yf;
    long y;
    x0=_ti->pic_x;
    xf=static_cast<long>(_ti->pic_x)+_ti->pic_width;
    y0=_ti->pic_y;
    yf=static_cast<long>(_ti->pic_y)+_ti->pic_height;
    if(pli>0){
      /*The rounding the codec uses when it builds its own crop rectangles.*/
      if(!(_ti->pixel_fmt&1)){
        x0=x0>>1;
        xf=xf+1>>1;
      }
      if(!(_ti->pixel_fmt&2)){
        y0=y0>>1;
        yf=yf+1>>1;
      }
    }
    /*Clamp to the buffer, then to a non negative extent, so a header that
       claims a picture bigger than the frame cannot walk off the plane.*/
    x0=std::max(x0,0L);
    y0=std::max(y0,0L);
    xf=std::min(xf,static_cast<long>(_ycbcr[pli].width));
    yf=std::min(yf,static_cast<long>(_ycbcr[pli].height));
    xf=std::max(xf,x0);
    yf=std::max(yf,y0);
    /*The shape goes in too, so the same pixels cropped differently do not hash
       the same.*/
    hash_u32(_h,static_cast<unsigned long>(xf-x0));
    hash_u32(_h,static_cast<unsigned long>(yf-y0));
    for(y=y0;y<yf;y++){
      hash_bytes(_h,_ycbcr[pli].data+_ycbcr[pli].ystride*y+x0,
       static_cast<size_t>(xf-x0));
    }
  }
}

/*Tries to open a Theora decoder on a BOS page. Anything else is ignored: this
   only reports on video.*/
void identify(decode_list &_streams,ogg_page *_og){
  ogg_stream_state test;
  ogg_packet       op;
  th_info          ti;
  int              headers;
  ogg_stream_init(&test,ogg_page_serialno(_og));
  ogg_stream_pagein(&test,_og);
  if(!ogg_stream_packetpeek(&test,&op)){
    ogg_stream_clear(&test);
    return;
  }
  th_info_init(&ti);
  headers=th_decode_headerin(&ti,nullptr,nullptr,&op);
  if(headers<0){
    th_info_clear(&ti);
    ogg_stream_clear(&test);
    return;
  }
  _streams.push_back(std::make_unique<decode_stream>(&test,&ti,headers));
  /*The identification header just went in, so step over it.*/
  if(headers>0)ogg_stream_packetout(&_streams.back()->os,nullptr);
}

void queue_page(decode_list &_streams,ogg_page *_og){
  size_t si;
  for(si=0;si<_streams.size();si++){
    if(ogg_page_serialno(_og)==_streams[si]->serialno){
      ogg_stream_pagein(&_streams[si]->os,_og);
    }
  }
}

/*Finishes the headers if they are still coming, then decodes and hashes every
   frame that is ready.*/
rehuff_theora::Status pump(decode_stream &_s,rehuff_theora::VideoDigest &_d){
  ogg_packet op;
  int        ret;
  while(_s.processing_headers){
    ret=ogg_stream_packetpeek(&_s.os,&op);
    /*Nothing there yet; the caller will feed us more.*/
    if(ret==0)break;
    /*A gap. Consume it rather than peeking at it again, which is how the
       obvious spelling of this loop spins forever.*/
    if(ret<0){
      if(ogg_stream_packetout(&_s.os,nullptr)==0)break;
      continue;
    }
    _s.processing_headers=th_decode_headerin(&_s.ti,&_s.tc,&_s.ts,&op);
    if(_s.processing_headers<0)return rehuff_theora::Status::headers_unparseable;
    /*The last header is left in the stream; th_packet_isheader skips it below.*/
    if(_s.processing_headers>0)ogg_stream_packetout(&_s.os,nullptr);
  }
  if(_s.processing_headers)return rehuff_theora::Status::ok;
  if(_s.td==nullptr){
    _s.td=th_decode_alloc(&_s.ti,_s.ts);
    if(_s.td==nullptr)return rehuff_theora::Status::headers_unparseable;
    _d.streams++;
    hash_u32(_d.hash,static_cast<unsigned long>(_s.ti.pic_width));
    hash_u32(_d.hash,static_cast<unsigned long>(_s.ti.pic_height));
  }
  while(ogg_stream_packetout(&_s.os,&op)>0){
    th_ycbcr_buffer ycbcr;
    if(th_packet_isheader(&op))continue;
    if(th_decode_packetin(_s.td,&op,nullptr)<0)continue;
    th_decode_ycbcr_out(_s.td,ycbcr);
    hash_picture(_d.hash,ycbcr,&_s.ti);
    _d.frames++;
  }
  return rehuff_theora::Status::ok;
}

}

namespace rehuff_theora{

Status decode_digest(std::FILE *_in,VideoDigest &_digest,const Options &_opts){
  decode_list    streams;
  ogg_sync_state oy;
  ogg_page       og;
  int            identifying;
  size_t         si;
  (void)_opts;
  _digest=VideoDigest{};
  _digest.hash=OC_FNV_OFFSET;
  identifying=1;
  ogg_sync_init(&oy);
  for(;;){
    /*Drain before refilling, so nothing is left stranded at end of file.*/
    while(ogg_sync_pageout(&oy,&og)>0){
      if(identifying&&ogg_page_bos(&og)){
        identify(streams,&og);
        continue;
      }
      /*The first page that is not a BOS ends the header block.*/
      identifying=0;
      queue_page(streams,&og);
    }
    for(si=0;si<streams.size();si++){
      Status st;
      st=pump(*streams[si],_digest);
      if(st!=Status::ok){
        ogg_sync_clear(&oy);
        return st;
      }
    }
    if(!fill_sync(_in,&oy))break;
  }
  ogg_sync_clear(&oy);
  /*A stream whose headers never completed carries no usable video.*/
  for(si=0;si<streams.size();si++){
    if(streams[si]->processing_headers)return Status::headers_truncated;
  }
  return Status::ok;
}

}
