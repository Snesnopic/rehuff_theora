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

/**
 * @brief Lossless Theora recompression.
 */
namespace rehuff_theora{

/**
 * @brief Project version, as set in CMakeLists.txt.
 * @return A static, never null, version string such as "0.1.0".
 */
const char *version() noexcept;

/**
 * @brief Outcome of @ref recompress().
 *
 * Everything other than @ref rehuff_theora::Status::ok leaves the output incomplete. The
 * command line tool reports any of them as exit status 1, which is what
 * upstream rehuff did.
 */
enum class Status{
  /** The whole input was rewritten. */
  ok=0,
  /** The input cannot be rewound, and it has to be read twice. */
  input_not_seekable,
  /** A Theora setup header did not parse. */
  headers_unparseable,
  /** The input ended while codec headers were still expected. */
  headers_truncated,
  /** A Theora stream sent headers after its data packets had started. */
  headers_after_data,
  /** The first page carrying complete packets had no granule position. */
  granulepos_missing,
  /** The recomputed initial granule position disagrees with the input. */
  granulepos_mismatch,
  /** A frame could not be re-encoded, so the output would have been truncated. */
  recode_failed
};

/**
 * @brief Knobs for @ref recompress().
 */
struct Options{
  /**
   * @brief Optional stream receiving per-stream DCT token histograms.
   *
   * Opened, and closed, by the caller. Null disables statistics output.
   */
  std::FILE *stats_out=nullptr;
  /**
   * @brief Optional stream receiving progress and diagnostic messages.
   *
   * Null, the default, silences them: a library has no business writing to a
   * host application's stderr uninvited. The command line tool passes stderr,
   * which reproduces upstream rehuff's output exactly.
   */
  std::FILE *log_out=nullptr;
  /**
   * @brief Whether the recomputed Huffman tables are written to @ref rehuff_theora::Options::log_out
   *        as a C source table, the way upstream rehuff does.
   *
   * Ignored when @ref rehuff_theora::Options::log_out is null.
   */
  bool dump_tables=false;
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
 * @param opts   Optional behaviour, see @ref rehuff_theora::Options.
 * @return @ref rehuff_theora::Status::ok on success, otherwise the reason it stopped.
 */
Status recompress(std::FILE *in,std::FILE *out,const Options &opts=Options{});

}

#endif
