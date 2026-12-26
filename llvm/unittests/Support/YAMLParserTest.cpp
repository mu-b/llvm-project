//===- unittest/Support/YAMLParserTest ------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/YAMLParser.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"
#include "gtest/gtest.h"

namespace llvm {

static void SuppressDiagnosticsOutput(const SMDiagnostic &, void *) {
  // Prevent SourceMgr from writing errors to stderr
  // to reduce noise in unit test runs.
}

// Assumes Ctx is an SMDiagnostic where Diag can be stored.
static void CollectDiagnosticsOutput(const SMDiagnostic &Diag, void *Ctx) {
  SMDiagnostic* DiagOut = static_cast<SMDiagnostic*>(Ctx);
  *DiagOut = Diag;
}

// Checks that the given input gives a parse error. Makes sure that an error
// text is available and the parse fails.
static void ExpectParseError(StringRef Message, StringRef Input) {
  SourceMgr SM;
  yaml::Stream Stream(Input, SM);
  SM.setDiagHandler(SuppressDiagnosticsOutput);
  EXPECT_FALSE(Stream.validate()) << Message << ": " << Input;
  EXPECT_TRUE(Stream.failed()) << Message << ": " << Input;
}

// Checks that the given input can be parsed without error.
static void ExpectParseSuccess(StringRef Message, StringRef Input) {
  SourceMgr SM;
  yaml::Stream Stream(Input, SM);
  EXPECT_TRUE(Stream.validate()) << Message << ": " << Input;
}

// Writes the structure and the scalar values below N in a compact form:
// {key: value}, [entry, entry], "block scalar" (escaped), plain scalars as
// they are and ~ for an empty node.
static void DumpNode(yaml::Node *N, raw_ostream &OS) {
  if (auto *Map = dyn_cast_or_null<yaml::MappingNode>(N)) {
    OS << '{';
    bool First = true;
    for (yaml::KeyValueNode &KV : *Map) {
      OS << (First ? "" : ", ");
      First = false;
      DumpNode(KV.getKey(), OS);
      OS << ": ";
      DumpNode(KV.getValue(), OS);
    }
    OS << '}';
  } else if (auto *Seq = dyn_cast_or_null<yaml::SequenceNode>(N)) {
    OS << '[';
    bool First = true;
    for (yaml::Node &Entry : *Seq) {
      OS << (First ? "" : ", ");
      First = false;
      DumpNode(&Entry, OS);
    }
    OS << ']';
  } else if (auto *Block = dyn_cast_or_null<yaml::BlockScalarNode>(N)) {
    OS << '"';
    OS.write_escaped(Block->getValue());
    OS << '"';
  } else if (auto *Scalar = dyn_cast_or_null<yaml::ScalarNode>(N)) {
    SmallString<32> Storage;
    OS << Scalar->getValue(Storage);
  } else {
    OS << '~';
  }
}

// Parses the single document in Input and returns what DumpNode writes for it,
// or "error" if the input is not accepted.
static std::string ParseAndDump(StringRef Input) {
  SourceMgr SM;
  SM.setDiagHandler(SuppressDiagnosticsOutput);
  yaml::Stream Stream(Input, SM);
  std::string Result;
  raw_string_ostream OS(Result);
  for (yaml::Document &Doc : Stream)
    DumpNode(Doc.getRoot(), OS);
  if (Stream.failed())
    return "error";
  return Result;
}

TEST(YAMLParser, ParsesEmptyArray) {
  ExpectParseSuccess("Empty array", "[]");
}

TEST(YAMLParser, ParsesComplexMap) {
  ExpectParseSuccess("Complex block map", "? a\n: b");
}

TEST(YAMLParser, FailsIfNotClosingArray) {
  ExpectParseError("Not closing array", "[");
  ExpectParseError("Not closing array", "  [  ");
  ExpectParseError("Not closing array", "  [x");
}

TEST(YAMLParser, ParsesEmptyArrayWithWhitespace) {
  ExpectParseSuccess("Array with spaces", "  [  ]  ");
  ExpectParseSuccess("All whitespaces", "\t\r\n[\t\n \t\r ]\t\r \n\n");
}

TEST(YAMLParser, ParsesEmptyObject) {
  ExpectParseSuccess("Empty object", "[{}]");
}

TEST(YAMLParser, ParsesObject) {
  ExpectParseSuccess("Object with an entry", "[{\"a\":\"/b\"}]");
}

TEST(YAMLParser, ParsesMultipleKeyValuePairsInObject) {
  ExpectParseSuccess("Multiple key, value pairs",
                     "[{\"a\":\"/b\",\"c\":\"d\",\"e\":\"f\"}]");
}

TEST(YAMLParser, FailsIfNotClosingObject) {
  ExpectParseError("Missing close on empty", "[{]");
  ExpectParseError("Missing close after pair", "[{\"a\":\"b\"]");
}

TEST(YAMLParser, FailsIfMissingColon) {
  ExpectParseError("Missing colon between key and value", "[{\"a\"\"/b\"}]");
  ExpectParseError("Missing colon between key and value", "[{\"a\" \"b\"}]");
}

TEST(YAMLParser, FailsOnMissingQuote) {
  // Missing open quote counts as a plain scalar per YAML spec
  // (Following is equivalent to JSON [{"a\":\"b\"": null}])
  ExpectParseSuccess("Missing open quote", "[{a\":\"b\"}]");
  // Closing quote is more strict -- plain scalars cannot start with a quote
  ExpectParseError("Missing closing quote", "[{\"a\":\"b}]");
}

TEST(YAMLParser, ParsesEscapedQuotes) {
  ExpectParseSuccess("Parses escaped string in key and value",
                     "[{\"a\":\"\\\"b\\\"  \\\" \\\"\"}]");
}

TEST(YAMLParser, ParsesEmptyString) {
  ExpectParseSuccess("Parses empty string in value", "[{\"a\":\"\"}]");
}

TEST(YAMLParser, ParsesMultipleObjects) {
  ExpectParseSuccess(
      "Multiple objects in array",
      "["
      " { \"a\" : \"b\" },"
      " { \"a\" : \"b\" },"
      " { \"a\" : \"b\" }"
      "]");
}

TEST(YAMLParser, FailsOnMissingComma) {
  ExpectParseError(
      "Missing comma",
      "["
      " { \"a\" : \"b\" }"
      " { \"a\" : \"b\" }"
      "]");
}

TEST(YAMLParser, ParsesSpacesInBetweenTokens) {
  ExpectParseSuccess(
      "Various whitespace between tokens",
      " \t \n\n \r [ \t \n\n \r"
      " \t \n\n \r { \t \n\n \r\"a\"\t \n\n \r :"
      " \t \n\n \r \"b\"\t \n\n \r } \t \n\n \r,\t \n\n \r"
      " \t \n\n \r { \t \n\n \r\"a\"\t \n\n \r :"
      " \t \n\n \r \"b\"\t \n\n \r } \t \n\n \r]\t \n\n \r");
}

TEST(YAMLParser, ParsesArrayOfArrays) {
  ExpectParseSuccess("Array of arrays", "[[]]");
}

TEST(YAMLParser, ParsesPlainScalars) {
  ExpectParseSuccess("Plain scalar", "hello");
  ExpectParseSuccess("Plain scalar beginning with a question mark", "?hello");
  ExpectParseSuccess("Plain scalar beginning with a colon", ":hello");
  ExpectParseSuccess("Plain scalar beginning with two colons", "::hello");
  ExpectParseSuccess("Plain scalar beginning with a hyphen", "-hello");
  ExpectParseSuccess("Multi-line plain scalar", "Hello\nworld");
  ExpectParseSuccess("Plain scalar with indicator characters",
                     "He-!l*lo, []world{}");
  ExpectParseSuccess("Plain scalar with indicator characters used as block key",
                     "He-!l*lo, []world{}: value");
  ExpectParseSuccess("Plain scalar in flow sequence", "hello");
  ExpectParseSuccess(
      "Plain scalar beginning with a question mark in flow sequence",
      "[ ?hello ]");
  ExpectParseSuccess("Plain scalar beginning with a colon in flow sequence",
                     "[ :hello ]");
  ExpectParseSuccess("Plain scalar beginning with two colons in flow sequence",
                     "[ ::hello ]");
  ExpectParseSuccess("Plain scalar beginning with a hyphen in flow sequence",
                     "[ -hello ]");
  ExpectParseSuccess("Multi-line plain scalar in flow sequence",
                     "[ Hello\nworld ]");
  ExpectParseSuccess(
      "Plain scalar with non-flow indicator characters in flow sequence",
      "[ He-!l*lo, world ]");
  ExpectParseSuccess(
      "Plain scalar with non-flow indicator characters used as flow key",
      "{ He-!l*lo, world: value } ");
  ExpectParseError(
      "Plain scalar with flow indicator characters inside flow sequence",
      "[ Hello[world ]");
  ExpectParseError(
      "Plain scalar with flow indicator characters inside flow key",
      "{ Hello[world: value }");
  // Multi-line plain scalar in keys is strictly invalid per the spec, but many
  // implementations accept it in flow keys nonetheless.  Block keys are not
  // accepted by any other implementation I can find.
  ExpectParseSuccess("Multi-line plain scalar in block key", "a\nb: c");
  ExpectParseSuccess("Multi-line plain scalar in flow key", "{\na\nb: c\n}");
}

TEST(YAMLParser, ParsesBlockLiteralScalars) {
  ExpectParseSuccess("Block literal scalar", "test: |\n  Hello\n  World\n");
  ExpectParseSuccess("Block literal scalar EOF", "test: |\n  Hello\n  World");
  ExpectParseSuccess("Empty block literal scalar header EOF", "test: | ");
  ExpectParseSuccess("Empty block literal scalar", "test: |\ntest2: 20");
  ExpectParseSuccess("Empty block literal scalar 2", "- | \n  \n\n \n- 42");
  ExpectParseSuccess("Block literal scalar in sequence",
                     "- |\n  Testing\n  Out\n\n- 22");
  ExpectParseSuccess("Block literal scalar in document",
                     "--- |\n  Document\n...");
  ExpectParseSuccess("Empty non indented lines still count",
                     "- |\n  First line\n \n\n  Another line\n\n- 2");
  ExpectParseSuccess("Comment in block literal scalar header",
                     "test: | # Comment \n  No Comment\ntest 2: | # Void");
  ExpectParseSuccess("Chomping indicators in block literal scalar header",
                     "test: |- \n  Hello\n\ntest 2: |+ \n\n  World\n\n\n");
  ExpectParseSuccess("Indent indicators in block literal scalar header",
                     "test: |1 \n  \n Hello \n  World\n");
  ExpectParseSuccess("Chomping and indent indicators in block literals",
                     "test: |-1\n Hello\ntest 2: |9+\n         World");
  ExpectParseSuccess("Trailing comments in block literals",
                     "test: |\n  Content\n # Trailing\n  #Comment\ntest 2: 3");
  ExpectParseError("Invalid block scalar header", "test: | failure");
  ExpectParseError("Invalid line indentation", "test: |\n  First line\n Error");
  ExpectParseError("Long leading space line", "test: |\n   \n  Test\n");
}

TEST(YAMLParser, BlockScalarIndentationIndicator) {
  // The content indentation of a block scalar with an indentation indicator is
  // the indentation level of its parent node plus the indicator (YAML 1.2.2,
  // 8.1.1.1).

  // The parent is a mapping that is not at the top.
  EXPECT_EQ(ParseAndDump("outer:\n"
                         "  key: |2\n"
                         "    text\n"
                         "  wide: |3\n"
                         "      text\n"
                         "  other: x\n"),
            "{outer: {key: \"text\\n\", wide: \" text\\n\", other: x}}");
  EXPECT_EQ(ParseAndDump("a:\n"
                         "  b:\n"
                         "    c: |1\n"
                         "     deep\n"
                         "    d: >2\n"
                         "      folded\n"
                         "      text\n"
                         "e: |1\n"
                         " top\n"),
            "{a: {b: {c: \"deep\\n\", d: \"folded text\\n\"}}, "
            "e: \"top\\n\"}");
  // The parent is a sequence, a mapping in a sequence or a sequence in a
  // sequence.
  EXPECT_EQ(ParseAndDump("- |2\n"
                         "  one\n"
                         "- k: |2\n"
                         "    two\n"
                         "  l: >2\n"
                         "    three\n"
                         "    four\n"
                         "- - |2\n"
                         "    five\n"
                         "  - six\n"),
            "[\"one\\n\", {k: \"two\\n\", l: \"three four\\n\"}, "
            "[\"five\\n\", six]]");
  // The parent is a sequence that is not indented under its key.
  EXPECT_EQ(ParseAndDump("k:\n"
                         "- |2\n"
                         "  one\n"
                         "- |3\n"
                         "   two\n"
                         "j: y\n"
                         "m:\n"
                         "  n:\n"
                         "  - |2\n"
                         "    three\n"
                         "  o: z\n"),
            "{k: [\"one\\n\", \"two\\n\"], j: y, "
            "m: {n: [\"three\\n\"], o: z}}");
  // The parent is an explicit key or value.
  EXPECT_EQ(ParseAndDump("m:\n"
                         "  ? |2\n"
                         "    key\n"
                         "  : |2\n"
                         "    value\n"
                         "  n: x\n"),
            "{m: {\"key\\n\": \"value\\n\", n: x}}");
  // Chomping indicators, in both orders, and lines past the indentation.
  EXPECT_EQ(ParseAndDump("a:\n"
                         "  b:\n"
                         "    c: >-2\n"
                         "      folded\n"
                         "      text\n"
                         "    d: |2+\n"
                         "      keep\n"
                         "\n"
                         "    e: |+2\n"
                         "      more\n"
                         "        indented\n"
                         "\n"
                         "    f: |2-\n"
                         "      strip\n"
                         "\n"
                         "    g: x\n"),
            "{a: {b: {c: \"folded text\", d: \"keep\\n\\n\", "
            "e: \"more\\n  indented\\n\\n\", f: \"strip\", g: x}}}");
  // The block ends where the indentation of its parent is reached.
  EXPECT_EQ(ParseAndDump("outer:\n"
                         "  key: |2\n"
                         "  other: x\n"),
            "{outer: {key: \"\", other: x}}");
  EXPECT_EQ(ParseAndDump("outer:\n"
                         "  key: |2\n"
                         "    text\n"
                         "# Comment\n"
                         "after: 1\n"),
            "{outer: {key: \"text\\n\"}, after: 1}");
  // At the top level the indicator and the column are the same.
  EXPECT_EQ(ParseAndDump("key: |2\n"
                         "    text\n"),
            "{key: \"  text\\n\"}");
  EXPECT_EQ(ParseAndDump("- >1\n"
                         "  folded\n"),
            "[\" folded\\n\"]");

  ExpectParseError("Text less indented than the indicator allows",
                   "outer:\n  key: |2\n   text\n");
  ExpectParseError("Text less indented than the indicator allows in a sequence",
                   "- - |2\n   text\n");
}

TEST(YAMLParser, NullTerminatedBlockScalars) {
  SourceMgr SM;
  yaml::Stream Stream("test: |\n  Hello\n  World\n", SM);
  yaml::Document &Doc = *Stream.begin();
  yaml::MappingNode *Map = cast<yaml::MappingNode>(Doc.getRoot());
  StringRef Value =
      cast<yaml::BlockScalarNode>(Map->begin()->getValue())->getValue();

  EXPECT_EQ(Value, "Hello\nWorld\n");
  EXPECT_EQ(Value.data()[Value.size()], '\0');
}

TEST(YAMLParser, HandlesEndOfFileGracefully) {
  ExpectParseError("In string starting with EOF", "[\"");
  ExpectParseError("In string hitting EOF", "[\"   ");
  ExpectParseError("In string escaping EOF", "[\"  \\");
  ExpectParseError("In array starting with EOF", "[");
  ExpectParseError("In array element starting with EOF", "[[], ");
  ExpectParseError("In array hitting EOF", "[[] ");
  ExpectParseError("In array hitting EOF", "[[]");
  ExpectParseError("In object hitting EOF", "{\"\"");
  // This one is valid, equivalent to the JSON {"": null}
  ExpectParseSuccess("In complex block map hitting EOF", "?");
  // Equivalent to JSON [null]
  ExpectParseSuccess("In block sequence hitting EOF", "-");
}

TEST(YAMLParser, HandlesNullValuesInKeyValueNodesGracefully) {
  ExpectParseError("KeyValueNode with null key", "? \"\n:");
  ExpectParseError("KeyValueNode with null value", "test: '");
}

TEST(YAMLParser, BlockSequenceEOF) {
  SourceMgr SM;
  yaml::Stream Stream("-", SM);
  EXPECT_TRUE(isa_and_present<yaml::SequenceNode>(Stream.begin()->getRoot()));
}

// Checks that the given string can be parsed into an identical string inside
// of an array.
static void ExpectCanParseString(StringRef String) {
  std::string StringInArray = (llvm::Twine("[\"") + String + "\"]").str();
  SourceMgr SM;
  yaml::Stream Stream(StringInArray, SM);
  yaml::SequenceNode *ParsedSequence
    = dyn_cast<yaml::SequenceNode>(Stream.begin()->getRoot());
  StringRef ParsedString
    = dyn_cast<yaml::ScalarNode>(
      static_cast<yaml::Node*>(ParsedSequence->begin()))->getRawValue();
  ParsedString = ParsedString.substr(1, ParsedString.size() - 2);
  EXPECT_EQ(String, ParsedString.str());
}

// Checks that parsing the given string inside an array fails.
static void ExpectCannotParseString(StringRef String) {
  std::string StringInArray = (llvm::Twine("[\"") + String + "\"]").str();
  ExpectParseError((Twine("When parsing string \"") + String + "\"").str(),
                   StringInArray);
}

TEST(YAMLParser, ParsesStrings) {
  ExpectCanParseString("");
  ExpectCannotParseString("\\");
  ExpectCannotParseString("\"");
  ExpectCanParseString(" ");
  ExpectCanParseString("\\ ");
  ExpectCanParseString("\\\"");
  ExpectCannotParseString("\"\\");
  ExpectCannotParseString(" \\");
  ExpectCanParseString("\\\\");
  ExpectCannotParseString("\\\\\\");
  ExpectCanParseString("\\\\\\\\");
  ExpectCanParseString("\\\" ");
  ExpectCannotParseString("\\\\\" ");
  ExpectCanParseString("\\\\\\\" ");
  ExpectCanParseString("    \\\\  \\\"  \\\\\\\"   ");
}

TEST(YAMLParser, WorksWithIteratorAlgorithms) {
  SourceMgr SM;
  yaml::Stream Stream("[\"1\", \"2\", \"3\", \"4\", \"5\", \"6\"]", SM);
  yaml::SequenceNode *Array
    = dyn_cast<yaml::SequenceNode>(Stream.begin()->getRoot());
  EXPECT_EQ(6, std::distance(Array->begin(), Array->end()));
}

TEST(YAMLParser, DefaultDiagnosticFilename) {
  SourceMgr SM;

  SMDiagnostic GeneratedDiag;
  SM.setDiagHandler(CollectDiagnosticsOutput, &GeneratedDiag);

  // When we construct a YAML stream over an unnamed string,
  // the filename is hard-coded as "YAML".
  yaml::Stream UnnamedStream("[]", SM);
  UnnamedStream.printError(UnnamedStream.begin()->getRoot(), "Hello, World!");
  EXPECT_EQ("YAML", GeneratedDiag.getFilename());
}

TEST(YAMLParser, DiagnosticFilenameFromBufferID) {
  SourceMgr SM;

  SMDiagnostic GeneratedDiag;
  SM.setDiagHandler(CollectDiagnosticsOutput, &GeneratedDiag);

  // When we construct a YAML stream over a named buffer,
  // we get its ID as filename in diagnostics.
  std::unique_ptr<MemoryBuffer> Buffer =
      MemoryBuffer::getMemBuffer("[]", "buffername.yaml");
  yaml::Stream Stream(Buffer->getMemBufferRef(), SM);
  Stream.printError(Stream.begin()->getRoot(), "Hello, World!");
  EXPECT_EQ("buffername.yaml", GeneratedDiag.getFilename());
}

TEST(YAMLParser, SameNodeIteratorOperatorNotEquals) {
  SourceMgr SM;
  yaml::Stream Stream("[\"1\", \"2\"]", SM);

  yaml::SequenceNode *Node = dyn_cast<yaml::SequenceNode>(
                                              Stream.begin()->getRoot());

  auto Begin = Node->begin();
  auto End = Node->end();

  EXPECT_NE(Begin, End);
  EXPECT_EQ(Begin, Begin);
  EXPECT_EQ(End, End);
}

TEST(YAMLParser, SameNodeIteratorOperatorEquals) {
  SourceMgr SM;
  yaml::Stream Stream("[\"1\", \"2\"]", SM);

  yaml::SequenceNode *Node = dyn_cast<yaml::SequenceNode>(
                                              Stream.begin()->getRoot());

  auto Begin = Node->begin();
  auto End = Node->end();

  EXPECT_NE(Begin, End);
  EXPECT_EQ(Begin, Begin);
  EXPECT_EQ(End, End);
}

TEST(YAMLParser, DifferentNodesIteratorOperatorNotEquals) {
  SourceMgr SM;
  yaml::Stream Stream("[\"1\", \"2\"]", SM);
  yaml::Stream AnotherStream("[\"1\", \"2\"]", SM);

  yaml::SequenceNode *Node = dyn_cast<yaml::SequenceNode>(
                                                  Stream.begin()->getRoot());
  yaml::SequenceNode *AnotherNode = dyn_cast<yaml::SequenceNode>(
                                              AnotherStream.begin()->getRoot());

  auto Begin = Node->begin();
  auto End = Node->end();

  auto AnotherBegin = AnotherNode->begin();
  auto AnotherEnd = AnotherNode->end();

  EXPECT_NE(Begin, AnotherBegin);
  EXPECT_NE(Begin, AnotherEnd);
  EXPECT_EQ(End, AnotherEnd);
}

TEST(YAMLParser, DifferentNodesIteratorOperatorEquals) {
  SourceMgr SM;
  yaml::Stream Stream("[\"1\", \"2\"]", SM);
  yaml::Stream AnotherStream("[\"1\", \"2\"]", SM);

  yaml::SequenceNode *Node = dyn_cast<yaml::SequenceNode>(
                                                    Stream.begin()->getRoot());
  yaml::SequenceNode *AnotherNode = dyn_cast<yaml::SequenceNode>(
                                             AnotherStream.begin()->getRoot());

  auto Begin = Node->begin();
  auto End = Node->end();

  auto AnotherBegin = AnotherNode->begin();
  auto AnotherEnd = AnotherNode->end();

  EXPECT_NE(Begin, AnotherBegin);
  EXPECT_NE(Begin, AnotherEnd);
  EXPECT_EQ(End, AnotherEnd);
}

TEST(YAMLParser, FlowSequenceTokensOutsideFlowSequence) {
  auto FlowSequenceStrs = {",", "]", "}"};
  SourceMgr SM;

  for (auto &Str : FlowSequenceStrs) {
    yaml::Stream Stream(Str, SM);
    yaml::Document &Doc = *Stream.begin();
    EXPECT_FALSE(Doc.skip());
  }
}

static void expectCanParseBool(StringRef S, bool Expected) {
  std::optional<bool> Parsed = yaml::parseBool(S);
  EXPECT_TRUE(Parsed.has_value());
  EXPECT_EQ(*Parsed, Expected);
}

static void expectCannotParseBool(StringRef S) {
  EXPECT_FALSE(yaml::parseBool(S).has_value());
}

TEST(YAMLParser, ParsesBools) {
  // Test true values.
  expectCanParseBool("ON", true);
  expectCanParseBool("On", true);
  expectCanParseBool("on", true);
  expectCanParseBool("TRUE", true);
  expectCanParseBool("True", true);
  expectCanParseBool("true", true);
  expectCanParseBool("Y", true);
  expectCanParseBool("y", true);
  expectCanParseBool("YES", true);
  expectCanParseBool("Yes", true);
  expectCanParseBool("yes", true);
  expectCannotParseBool("1");

  // Test false values.
  expectCanParseBool("FALSE", false);
  expectCanParseBool("False", false);
  expectCanParseBool("false", false);
  expectCanParseBool("N", false);
  expectCanParseBool("n", false);
  expectCanParseBool("NO", false);
  expectCanParseBool("No", false);
  expectCanParseBool("no", false);
  expectCanParseBool("OFF", false);
  expectCanParseBool("Off", false);
  expectCanParseBool("off", false);
  expectCannotParseBool("0");
}

// Checks that the given string can be parsed into an expected scalar value.
static void expectCanParseScalar(StringRef Input, StringRef Expected) {
  SourceMgr SM;
  yaml::Stream Stream(Input, SM);
  yaml::Node *Root = Stream.begin()->getRoot();
  ASSERT_NE(Root, nullptr);
  auto *ScalarNode = dyn_cast<yaml::ScalarNode>(Root);
  ASSERT_NE(ScalarNode, nullptr);
  SmallVector<char> Storage;
  StringRef Result = ScalarNode->getValue(Storage);
  EXPECT_EQ(Result, Expected);
}

TEST(YAMLParser, UnfoldsScalarValue) {
  // Double-quoted values
  expectCanParseScalar("\"\"", "");
  expectCanParseScalar("\"  \t\t  \t\t  \"", "  \t\t  \t\t  ");
  expectCanParseScalar("\"\n\"", " ");
  expectCanParseScalar("\"\r\"", " ");
  expectCanParseScalar("\"\r\n\"", " ");
  expectCanParseScalar("\"\n\n\"", "\n");
  expectCanParseScalar("\"\r\r\"", "\n");
  expectCanParseScalar("\"\n\r\"", "\n");
  expectCanParseScalar("\"\r\n\r\n\"", "\n");
  expectCanParseScalar("\"\n\n\n\"", "\n\n");
  expectCanParseScalar("\"\r\r\r\"", "\n\n");
  expectCanParseScalar("\"\r\n\r\n\r\n\"", "\n\n");
  expectCanParseScalar("\" \t \t \n\t \t \t\r \t \t \"", "\n");
  expectCanParseScalar("\" \t A \t \n \t B \t \"", " \t A B \t ");
  expectCanParseScalar("\" \t \\ \r\r\t \\  \t \"", " \t  \n  \t ");
  expectCanParseScalar("\"A\nB\"", "A B");
  expectCanParseScalar("\"A\rB\"", "A B");
  expectCanParseScalar("\"A\r\nB\"", "A B");
  expectCanParseScalar("\"A\n\nB\"", "A\nB");
  expectCanParseScalar("\"A\r\rB\"", "A\nB");
  expectCanParseScalar("\"A\n\rB\"", "A\nB");
  expectCanParseScalar("\"A\r\n\r\nB\"", "A\nB");
  expectCanParseScalar("\"A\n\n\nB\"", "A\n\nB");
  expectCanParseScalar("\"A\r\r\rB\"", "A\n\nB");
  expectCanParseScalar("\"A\r\n\r\n\r\nB\"", "A\n\nB");
  expectCanParseScalar("\"A \t \t \n\t \t \t B\"", "A B");
  expectCanParseScalar("\"A \t \t \n\t \t \t\r \t \t B\"", "A\nB");
  expectCanParseScalar("\"A \t \t \n\t \t \t\r\n \t \r  \t B\"", "A\n\nB");
  expectCanParseScalar("\"A\\\rB\"", "AB");
  expectCanParseScalar("\"A\\\nB\"", "AB");
  expectCanParseScalar("\"A\\\r\nB\"", "AB");
  expectCanParseScalar("\"A \t \\\rB\"", "A \t B");
  expectCanParseScalar("\"A  \t\\\nB\"", "A  \tB");
  expectCanParseScalar("\"A\t  \\\r\nB\"", "A\t  B");
  expectCanParseScalar("\"A\\\r\rB\"", "A B");
  expectCanParseScalar("\"A\\\n\nB\"", "A B");
  expectCanParseScalar("\"A\\\r\n\r\nB\"", "A B");
  expectCanParseScalar("\"A\\\r\r\rB\"", "A\nB");
  expectCanParseScalar("\"A\\\n\n\nB\"", "A\nB");
  expectCanParseScalar("\"A\\\r\n\r\n\r\nB\"", "A\nB");
  expectCanParseScalar("\"A\r\\ \rB\"", "A   B");
  // Single-quoted values
  expectCanParseScalar("''", "");
  expectCanParseScalar("'  \t\t  \t\t  '", "  \t\t  \t\t  ");
  expectCanParseScalar("'\n'", " ");
  expectCanParseScalar("'\r'", " ");
  expectCanParseScalar("'\r\n'", " ");
  expectCanParseScalar("'\n\n'", "\n");
  expectCanParseScalar("'\r\r'", "\n");
  expectCanParseScalar("'\n\r'", "\n");
  expectCanParseScalar("'\r\n\r\n'", "\n");
  expectCanParseScalar("'\n\n\n'", "\n\n");
  expectCanParseScalar("'\r\r\r'", "\n\n");
  expectCanParseScalar("'\r\n\r\n\r\n'", "\n\n");
  expectCanParseScalar("' \t \t \n\t \t \t\r \t \t '", "\n");
  expectCanParseScalar("' \t A \t \n \t B \t '", " \t A B \t ");
  expectCanParseScalar("'A\nB'", "A B");
  expectCanParseScalar("'A\rB'", "A B");
  expectCanParseScalar("'A\r\nB'", "A B");
  expectCanParseScalar("'A\n\nB'", "A\nB");
  expectCanParseScalar("'A\r\rB'", "A\nB");
  expectCanParseScalar("'A\n\rB'", "A\nB");
  expectCanParseScalar("'A\r\n\r\nB'", "A\nB");
  expectCanParseScalar("'A\n\n\nB'", "A\n\nB");
  expectCanParseScalar("'A\r\r\rB'", "A\n\nB");
  expectCanParseScalar("'A\r\n\r\n\r\nB'", "A\n\nB");
  expectCanParseScalar("'A \t \t \n\t \t \t B'", "A B");
  expectCanParseScalar("'A \t \t \n\t \t \t\r \t \t B'", "A\nB");
  expectCanParseScalar("'A \t \t \n\t \t \t\r\n \t \r  \t B'", "A\n\nB");
  // Plain values
  expectCanParseScalar("A  \t \r \n \t \r\n \t\r\r\t  ", "A");
  expectCanParseScalar("A \t \n \t B", "A B");
  expectCanParseScalar("A\nB", "A B");
  expectCanParseScalar("A\rB", "A B");
  expectCanParseScalar("A\r\nB", "A B");
  expectCanParseScalar("A\n\nB", "A\nB");
  expectCanParseScalar("A\r\rB", "A\nB");
  expectCanParseScalar("A\n\rB", "A\nB");
  expectCanParseScalar("A\r\n\r\nB", "A\nB");
  expectCanParseScalar("A\n\n\nB", "A\n\nB");
  expectCanParseScalar("A\r\r\rB", "A\n\nB");
  expectCanParseScalar("A\r\n\r\n\r\nB", "A\n\nB");
  expectCanParseScalar("A \t \t \n\t \t \t B", "A B");
  expectCanParseScalar("A \t \t \n\t \t \t\r \t \t B", "A\nB");
  expectCanParseScalar("A \t \t \n\t \t \t\r\n \t \r  \t B", "A\n\nB");
}

} // end namespace llvm
