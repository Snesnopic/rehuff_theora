/**
 * @file rehuff_theora.hpp
 * @brief Lossless recompression of Ogg Theora streams.
 *
 * The Theora bitstream carries the Huffman tables used for DCT token entropy
 * coding in its setup header. Encoders normally emit a fixed default set, which
 * is rarely optimal for the symbol frequencies of any particular file. This
 * library re-derives the tables from the actual frequencies and re-encodes the
 * entropy-coded layer with them, leaving the decoded video bit-exact.
 *
 * Derived from the rehuff example of the theora-exp project by Timothy B.
 * Terriberry, Xiph.Org Foundation. See LICENSE.
 */
#ifndef REHUFF_THEORA_HPP
#define REHUFF_THEORA_HPP

#include <cstdio>

namespace rehuff_theora{

/**
 * @brief Project version, as set in CMakeLists.txt.
 */
const char *version() noexcept;

/**
 * @brief What to do with the Huffman tables that were computed for a file.
 */
enum class TableDump{
  /** Discard them. */
  none,
  /** Print them to stderr as a C source table, the way upstream rehuff does. */
  c_source_to_stderr
};

/**
 * @brief Knobs for @ref recompress.
 */
struct Options{
  /**
   * @brief Optional stream receiving per-stream DCT token histograms.
   *
   * Opened, and closed, by the caller. Null disables statistics output.
   */
  std::FILE *stats_out=nullptr;
  /**
   * @brief Whether the recomputed Huffman tables are dumped to stderr.
   *
   * Defaults to @ref TableDump::none, because a library has no business
   * writing 80 tables to a host application's stderr. The command line tool
   * asks for @ref TableDump::c_source_to_stderr to stay compatible with
   * upstream rehuff.
   */
  TableDump table_dump=TableDump::none;
};

/**
 * @brief Rewrites the Theora streams of an Ogg file with optimal Huffman tables.
 *
 * Non-Theora logical streams are passed through. The input must be seekable:
 * the file is read twice, once to gather token frequencies and once to
 * re-encode.
 *
 * Neither stream is closed; both stay owned by the caller.
 *
 * @param in     Seekable Ogg input.
 * @param out    Destination for the rewritten Ogg stream.
 * @param opts   Optional behaviour, see @ref Options.
 * @return 0 on success.
 */
int recompress(std::FILE *in,std::FILE *out,const Options &opts=Options{});

}

#endif
