/*
 *  Stage : a multi-robot simulator.
 *  Copyright (C) 2001-2011 Richard Vaughan, Andrew Howard and Brian Gerkey.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */
/*
 * Desc: A class for reading in the world file.
 * Authors: Andrew Howard <ahoward@usc.edu>
 *          Richard Vaughan (rtv) <vaughan@sfu.ca>
 *          Douglas S. Blank <dblank@brynmawr.edu>
 *
 * Date: 15 Nov 2001
 * CVS info: $Id$
 */

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h> // for PATH_MAX
#include <math.h>
#include <sstream>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

//#define DEBUG

#include "replace.h" // for dirname(3)
#include "stage.hh"
#include "worldfile.hh"
using namespace Stg;

// the isblank() macro is not standard - it's a GNU extension
// and it doesn't work for me, so here's an implementation - rtv
#ifndef isblank
#define isblank(a) (a == ' ' || a == '\t')
#endif


///////////////////////////////////////////////////////////////////////////
// Default constructor
Worldfile::Worldfile()
    : tokens(), macros(), entities(), properties(), filename(), unit_length(1.0),
      unit_angle(M_PI / 180.0)
{
}

///////////////////////////////////////////////////////////////////////////
// Destructor
Worldfile::~Worldfile()
{
  ClearProperties();
  ClearMacros();
  ClearEntities();
  ClearTokens();
}

bool Worldfile::ReadSource(const std::string &path, std::string &resolved, std::string &text)
{
  // Read the whole file. fopen, not ifstream, so errno says why it failed.
  auto slurp = [&text](const std::string &p) {
    // Regular files only: reading a device such as /dev/zero would never end.
    struct stat st;
    if (stat(p.c_str(), &st) == 0 && !S_ISREG(st.st_mode)) {
      errno = S_ISDIR(st.st_mode) ? EISDIR : EINVAL;
      return false;
    }
    FILE *fp = fopen(p.c_str(), "rb");
    if (!fp)
      return false;
    text.clear();
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0)
      text.append(buf, n);
    fclose(fp);
    return true;
  };

  if (slurp(path)) {
    PRINT_DEBUG1("Loading: %s", path.c_str());
    resolved = path;
    return true;
  }
  const int open_errno = errno;

  // Else look for the file's basename in each STAGEPATH directory. Split a
  // copy of STAGEPATH: strtok() on getenv()'s pointer used to write NULs
  // into the environment.
  const char *stagepath = getenv("STAGEPATH");
  if (stagepath != NULL) {
    char *tmp = strdup(path.c_str());
    const std::string base(basename(tmp));
    free(tmp);

    std::istringstream dirs(stagepath);
    std::string dir;
    while (std::getline(dirs, dir, ':')) {
      if (dir.empty())
        continue;
      const std::string fullpath(dir + "/" + base);
      if (slurp(fullpath)) {
        PRINT_DEBUG1("Loading: %s", fullpath.c_str());
        resolved = fullpath;
        return true;
      }
    }
  }
  errno = open_errno; // report why the path as given failed
  return false;
}

///////////////////////////////////////////////////////////////////////////
// Load world file from stream
bool Worldfile::Load(std::istream &world_content, const std::string &filename)
{
  this->filename = filename; // required to resolve paths to relative-path based includes

  ClearTokens();
  std::stringstream text;
  text << world_content.rdbuf();
  sources.push_back(CSource{ filename, text.str(), -1, {} });

  if (!LoadTokens(0, 0))
    return false;

  return LoadCommon();
}

// Load world from file
bool Worldfile::Load(const std::string &filename)
{
  this->filename = filename;
  ClearTokens();

  std::string resolved, text;
  if (!ReadSource(filename, resolved, text)) {
    PRINT_ERR2("unable to open world file %s : %s", filename.c_str(), strerror(errno));
    return false;
  }
  // If the file was found through STAGEPATH, later relative paths (includes,
  // bitmaps) are relative to where it was found.
  this->filename = resolved;
  sources.push_back(CSource{ filename, text, -1, {} });

  if (!LoadTokens(0, 0))
    return false;

  return LoadCommon();
}

bool Worldfile::LoadCommon()
{
  read_errors = 0;

  // Parse the tokens to identify entities
  if (!ParseTokens())
    return false;

  // Dump contents and exit if this file is meant for debugging only.
  // Load() still returns false so nothing is simulated; callers use
  // IsTestFile() to tell this apart from a real load failure.
  if (ReadInt(0, "test", 0) != 0) {
    test_file = true;
    printf("[%s is a test file: dumping its contents, not simulating]\n", filename.c_str());
    DumpTokens();
    DumpMacros();
    DumpEntities();
    DumpProperties();
    return false;
  }

  // Work out what the length units are
  const std::string &unitl = ReadString(0, "unit_length", "m");
  if (unitl == "m")
    this->unit_length = 1.0;
  else if (unitl == "cm")
    this->unit_length = 0.01;
  else if (unitl == "mm")
    this->unit_length = 0.001;

  // Work out what the angle units are
  const std::string &unita = ReadString(0, "unit_angle", "degrees");
  if (unita == "degrees")
    this->unit_angle = M_PI / 180;
  else if (unita == "radians")
    this->unit_angle = 1;

  return true;
}

///////////////////////////////////////////////////////////////////////////
// Save world to file
bool Worldfile::Save(const std::string &filename)
{
  // Open file
  FILE *file = fopen(filename.c_str(), "w+");
  if (!file) {
    PRINT_ERR2("unable to save world file %s : %s", filename.c_str(), strerror(errno));
    return false;
  }

  // TODO - make a backup before saving the file

  // Write the current set of tokens to the file
  if (!SaveTokens(file)) {
    fclose(file);
    return false;
  }

  fclose(file);
  return true;
}

///////////////////////////////////////////////////////////////////////////
// Check for unused properties and print warnings
bool Worldfile::WarnUnused()
{
  bool unused = false;

  // in the order the properties appear in the file
  for (CProperty *property : property_order) {
    if (!property->used) {
      const char *type = GetEntityType(property->entity);
      Report(false, property->token,
             "property '%s' in '%s' is not used (misspelled, or not valid here?)",
             property->name.c_str(), (type && type[0]) ? type : "world");
      unused = true;
    }
  }

  return unused;
}

void Worldfile::ReportError(int entity, const char *message)
{
  int token = -1;
  for (CProperty *property : property_order)
    if (property->entity == entity) {
      token = property->token;
      break;
    }
  const char *type = GetEntityType(entity);
  Report(true, token, "%s '%s': %s", "model", type ? type : "?", message);
  read_errors++;
}

void Worldfile::MarkUsed(int entity, const char *name)
{
  CProperty *property = GetProperty(entity, name);
  if (property)
    property->used = true;
}

void Worldfile::MarkUsed(int entity)
{
  for (CProperty *property : property_order) {
    // is the property's entity this entity or one of its descendants?
    for (int e = property->entity; e >= 0; e = GetEntityParent(e))
      if (e == entity) {
        property->used = true;
        break;
      }
  }
}

///////////////////////////////////////////////////////////////////////////
// Messages

void Worldfile::ReportAt(bool error, int source, int line, int col, const std::string &message)
{
  // Errors and warnings both go to stderr, so they stay in order.
  fprintf(stderr, "%s: ", error ? "\033[41merr\033[0m" : "\033[44mwarn\033[0m");
  if (source >= 0 && source < (int)sources.size())
    fprintf(stderr, "%s:%d:%d: ", sources[source].name.c_str(), line, col);
  fprintf(stderr, "%s\n", message.c_str());

  if (source >= 0 && source < (int)sources.size()) {
    // quote the line, with a caret under the column. Index the line starts
    // once per file, so many messages about a big file stay cheap.
    CSource &src = sources[source];
    const std::string &text = src.text;
    if (src.line_starts.empty()) {
      src.line_starts.push_back(0);
      for (size_t i = 0; i < text.size(); ++i)
        if (text[i] == '\n' || (text[i] == '\r' && (i + 1 >= text.size() || text[i + 1] != '\n')))
          src.line_starts.push_back(i + 1);
    }
    const size_t start = (line >= 1 && line <= (int)src.line_starts.size())
        ? src.line_starts[line - 1]
        : text.size();
    size_t end = text.find_first_of("\r\n", start);
    if (end == std::string::npos)
      end = text.size();
    if (start < text.size()) {
      const std::string quoted(text, start, end - start);
      // keep tabs in the caret line so it lines up under the quoted text
      std::string caret;
      for (int c = 0; c < col - 1 && c < (int)quoted.size(); ++c)
        caret += (quoted[c] == '\t') ? '\t' : ' ';
      fprintf(stderr, "%6d | %s\n       | %s^\n", line, quoted.c_str(), caret.c_str());
    }

    // where this file was included from, innermost first
    for (int s = source; sources[s].included_from >= 0;) {
      const int inc = sources[s].included_from;
      fprintf(stderr, "       (in file included from %s)\n", Where(inc).c_str());
      s = tokens[inc].source;
    }
  }

  // which macros were being expanded, innermost first
  for (int m = (int)macro_expansion.size() - 1; m >= 0; --m)
    fprintf(stderr, "       (while expanding macro '%s' used at %s)\n",
            macro_expansion[m]->macroname.c_str(), Where(expansion_sites[m]).c_str());
}

void Worldfile::Report(bool error, int token, const char *format, ...)
{
  char message[1024];
  va_list args;
  va_start(args, format);
  vsnprintf(message, sizeof(message), format, args);
  va_end(args);

  if (token >= 0 && token < (int)tokens.size()) {
    const CToken &t = tokens[token];
    ReportAt(error, t.source, t.line, t.col, message);
  } else
    ReportAt(error, -1, 0, 0, std::string(filename) + ": " + message);
}

std::string Worldfile::Where(int token) const
{
  if (token < 0 || token >= (int)tokens.size())
    return filename;
  const CToken &t = tokens[token];
  return sources[t.source].name + ":" + std::to_string(t.line) + ":" + std::to_string(t.col);
}

std::string Worldfile::Describe(int token) const
{
  if (token < 0 || token >= (int)tokens.size())
    return "the end of the file";
  const CToken &t = tokens[token];
  switch (t.type) {
  case TokenWord: return "the word '" + t.value + "'";
  case TokenNum: return "the number " + t.value;
  case TokenString: return "the string \"" + t.value + "\"";
  case TokenOpenEntity: return "'('";
  case TokenCloseEntity: return "')'";
  case TokenOpenTuple: return "'['";
  case TokenCloseTuple: return "']'";
  case TokenEOL: return "the end of the line";
  case TokenComment: return "a comment";
  default: return "'" + t.value + "'";
  }
}

///////////////////////////////////////////////////////////////////////////
// Tokenizer: one pass over a file's text. Tokens keep everything,
// including spaces, comments and newlines, because Save() writes the token
// list back out.

static inline bool IsWordChar(char c)
{
  return isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_' || c == '[' || c == ']';
}

static inline bool IsNumChar(char c)
{
  return c != 0 && strchr("+-.0123456789", c) != NULL;
}

bool Worldfile::LoadTokens(int source, int include)
{
  const std::string &text = sources[source].text;
  const size_t n = text.size();
  size_t pos = 0;
  int line = 1;
  size_t line_start = 0;

  while (pos < n) {
    const char ch = text[pos];
    const size_t start = pos;
    const int col = (int)(start - line_start) + 1;

    if (ch == '#') { // comment, to the end of the line
      while (pos < n && text[pos] != '\n' && text[pos] != '\r')
        pos++;
      AddToken(TokenComment, text.substr(start, pos - start), include, source, line, col);
    } else if (isalpha((unsigned char)ch)) {
      while (pos < n && IsWordChar(text[pos]))
        pos++;
      AddToken(TokenWord, text.substr(start, pos - start), include, source, line, col);
      if (tokens.back().value == "include"
          && !LoadTokenInclude(source, include, pos, line, line_start))
        return false;
    } else if (IsNumChar(ch)) {
      while (pos < n && IsNumChar(text[pos]))
        pos++;
      AddToken(TokenNum, text.substr(start, pos - start), include, source, line, col);
    } else if (ch == ' ' || ch == '\t') {
      while (pos < n && (text[pos] == ' ' || text[pos] == '\t'))
        pos++;
      AddToken(TokenSpace, text.substr(start, pos - start), include, source, line, col);
    } else if (ch == '"') {
      pos++;
      while (pos < n && text[pos] != '"' && text[pos] != '\n' && text[pos] != '\r')
        pos++;
      if (pos >= n || text[pos] != '"') {
        ReportAt(true, source, line, col, "string is not closed: missing '\"' before the end of the line");
        return false;
      }
      AddToken(TokenString, text.substr(start + 1, pos - start - 1), include, source, line, col);
      pos++;
    } else if (ch == '(' || ch == ')' || ch == '[' || ch == ']') {
      const int type = ch == '(' ? TokenOpenEntity
          : ch == ')'            ? TokenCloseEntity
          : ch == '['            ? TokenOpenTuple
                                 : TokenCloseTuple;
      AddToken(type, std::string(1, ch), include, source, line, col);
      pos++;
    } else if (ch == '\r' || ch == '\n') {
      // CR, LF, CR LF and LF CR are each one end of line
      pos++;
      if (pos < n && (text[pos] == '\r' || text[pos] == '\n') && text[pos] != ch)
        pos++;
      AddToken(TokenEOL, "\n", include, source, line, col);
      line++;
      line_start = pos;
    } else {
      char message[256];
      if (ch == ',')
        snprintf(message, sizeof message, "unexpected ','; separate values with spaces, not commas");
      else if (ch == '=')
        snprintf(message, sizeof message, "unexpected '='; write 'name value', not 'name = value'");
      else if (ch == '{' || ch == '}')
        snprintf(message, sizeof message, "unexpected '%c'; use ( ) around a model's properties", ch);
      else if (ch == ';')
        snprintf(message, sizeof message, "unexpected ';'; lines don't need a terminator");
      else if (ch == '\'')
        snprintf(message, sizeof message, "unexpected \"'\"; strings use double quotes");
      else if (isprint((unsigned char)ch))
        snprintf(message, sizeof message, "unexpected character '%c'", ch);
      else
        snprintf(message, sizeof message, "unexpected byte 0x%02x", (unsigned char)ch);
      ReportAt(true, source, line, col, message);
      return false;
    }
  }
  return true;
}

bool Worldfile::LoadTokenInclude(int source, int include, size_t &pos, int &line,
                                 size_t &line_start)
{
  const std::string &text = sources[source].text;
  const size_t n = text.size();
  const int include_token = (int)tokens.size() - 1;
  const char *usage = "include needs a file name in quotes: include \"file.inc\"";

  // blanks, then the quoted file name
  if (pos >= n || (text[pos] != ' ' && text[pos] != '\t')) {
    Report(true, include_token, "%s", usage);
    return false;
  }
  const size_t space = pos;
  while (pos < n && (text[pos] == ' ' || text[pos] == '\t'))
    pos++;
  AddToken(TokenSpace, text.substr(space, pos - space), include, source, line,
           (int)(space - line_start) + 1);

  if (pos >= n || text[pos] != '"') {
    ReportAt(true, source, line, (int)(pos - line_start) + 1, usage);
    return false;
  }
  const size_t quote = pos++;
  while (pos < n && text[pos] != '"' && text[pos] != '\n' && text[pos] != '\r')
    pos++;
  if (pos >= n || text[pos] != '"') {
    ReportAt(true, source, line, (int)(quote - line_start) + 1,
             "string is not closed: missing '\"' before the end of the line");
    return false;
  }
  const std::string name(text, quote + 1, pos - quote - 1);
  AddToken(TokenString, name, include, source, line, (int)(quote - line_start) + 1);
  const int name_token = (int)tokens.size() - 1;
  pos++;

  // A relative name is relative to the world file's directory (as it has
  // always been, also for includes inside include files).
  std::string fullpath;
  if (name[0] == '/' || name[0] == '~')
    fullpath = name;
  else {
    char *tmp = strdup(this->filename.c_str());
    const std::string dir(dirname(tmp));
    free(tmp);
    if (this->filename[0] == '/' || this->filename[0] == '~')
      fullpath = dir + "/" + name;
    else {
      char cwd[PATH_MAX];
      if (!getcwd(cwd, sizeof cwd)) {
        PRINT_ERR2("unable to get cwd %d: %s", errno, strerror(errno));
        return false;
      }
      fullpath = std::string(cwd) + "/" + dir + "/" + name;
    }
  }

  printf("[Include %s]", name.c_str());
  fflush(stdout);

  std::string resolved, included;
  if (!ReadSource(fullpath, resolved, included)) {
    Report(true, name_token, "unable to open include file \"%s\": %s", name.c_str(),
           strerror(errno));
    return false;
  }

  // Terminate the include line (the newline itself is skipped below)
  AddToken(TokenEOL, "\n", include, source, line, (int)(pos - line_start) + 1);

  sources.push_back(CSource{ name, included, include_token, {} });
  if (!LoadTokens((int)sources.size() - 1, include + 1))
    return false;

  // Skip the rest of the include line, including its newline. Anything
  // there besides blanks is lost (it is not in the token list), so say so.
  const size_t rest = pos;
  while (pos < n && text[pos] != '\n' && text[pos] != '\r')
    pos++;
  if (text.find_first_not_of(" \t", rest) < pos)
    ReportAt(false, source, line, (int)(text.find_first_not_of(" \t", rest) - line_start) + 1,
             "text after an include on the same line is ignored");
  if (pos < n) {
    const char eol = text[pos++];
    if (pos < n && (text[pos] == '\r' || text[pos] == '\n') && text[pos] != eol)
      pos++;
    line++;
    line_start = pos;
  }
  return true;
}

///////////////////////////////////////////////////////////////////////////
// Save tokens to a file.
bool Worldfile::SaveTokens(FILE *file)
{
  for (unsigned int i = 0; i < this->tokens.size(); i++) {
    CToken *token = &this->tokens[i];

    if (token->include > 0)
      continue;
    if (token->type == TokenString)
      fprintf(file, "\"%s\"", token->value.c_str());
    else
      fprintf(file, "%s", token->value.c_str());
  }
  return true;
}

///////////////////////////////////////////////////////////////////////////
// Clear the token list
void Worldfile::ClearTokens()
{
  tokens.clear();
  sources.clear();
}

///////////////////////////////////////////////////////////////////////////
// Add a token to the token list
void Worldfile::AddToken(int type, const std::string &value, int include, int source, int line,
                         int col)
{
  tokens.emplace_back(include, type, value, source, line, col);
}

///////////////////////////////////////////////////////////////////////////
// Set a token value in the token list
bool Worldfile::SetTokenValue(int index, const char *value)
{
  assert(index >= 0 && index < (int)this->tokens.size());
  tokens[index].value = value;
  return true;
}

///////////////////////////////////////////////////////////////////////////
// Get the value of a token
const char *Worldfile::GetTokenValue(int index)
{
  assert(index >= 0 && index < (int)this->tokens.size());
  return this->tokens[index].value.c_str();
}

///////////////////////////////////////////////////////////////////////////
// Dump the token list (for debugging).
void Worldfile::DumpTokens()
{
  int line;

  line = 1;
  printf("\n## begin tokens\n");
  printf("## %4d : ", line);

  for (const CToken &tok : tokens) {
    if (tok.value[0] == '\n')
      printf("[\\n]\n## %4d : %02d ", ++line, tok.include);
    else
      printf("[%s] ", tok.value.c_str());
  }
  printf("\n");
  printf("## end tokens\n");
}

///////////////////////////////////////////////////////////////////////////
// Parser. Positions for messages come from the tokens themselves.

// Parse tokens into entities and properties.
bool Worldfile::ParseTokens()
{
  ClearEntities();
  ClearProperties();

  // Add in the "global" entity.
  const int entity = AddEntity(-1, "");

  for (int i = 0; i < (int)this->tokens.size(); i++) {
    const CToken &token = tokens[i];

    switch (token.type) {
    case TokenWord:
      if (token.value == "include") {
        if (!ParseTokenInclude(&i))
          return false;
      } else if (token.value == "define") {
        if (!ParseTokenDefine(&i))
          return false;
      } else {
        if (!ParseTokenWord(entity, &i))
          return false;
      }
      break;
    case TokenComment: break;
    case TokenSpace: break;
    case TokenEOL: break;
    case TokenCloseEntity: Report(true, i, "')' without a matching '('"); return false;
    default:
      Report(true, i, "expected a property or model name, found %s", Describe(i).c_str());
      return false;
    }
  }
  return true;
}

// Parse an include statement (its file was read by the tokenizer)
bool Worldfile::ParseTokenInclude(int *index)
{
  for (int i = *index + 1; i < (int)this->tokens.size(); i++) {
    switch (tokens[i].type) {
    case TokenString: break;
    case TokenSpace: break;
    case TokenEOL: *index = i; return true;
    default:
      Report(true, i, "unexpected %s after include \"file\"", Describe(i).c_str());
      return false;
    }
  }
  Report(true, *index, "incomplete include statement");
  return false;
}

// Parse a macro definition: define <name> <type> ( <body> )
bool Worldfile::ParseTokenDefine(int *index)
{
  int nametoken = -1, typetoken = -1;
  const char *usage = "a macro definition looks like: define <name> <type> ( ... )";

  for (int i = *index + 1, count = 0; i < (int)this->tokens.size(); i++) {
    const CToken &token = tokens[i];

    switch (token.type) {
    case TokenWord:
      if (count == 0) {
        if (nametoken < 0)
          nametoken = i;
        else if (typetoken < 0)
          typetoken = i;
        else {
          Report(true, i, "extra word '%s' in the definition of macro '%s'; %s",
                 token.value.c_str(), tokens[nametoken].value.c_str(), usage);
          return false;
        }
      } else if (nametoken < 0 || typetoken < 0) {
        Report(true, *index, "missing name in macro definition; %s", usage);
        return false;
      }
      break;
    case TokenOpenEntity: count++; break;
    case TokenCloseEntity:
      count--;
      if (count == 0) {
        // "define name ( )" or "define ( )": no entity type to expand to
        if (nametoken < 0 || typetoken < 0) {
          Report(true, *index, "missing name in macro definition; %s", usage);
          return false;
        }
        AddMacro(nametoken, typetoken, i);
        *index = i;
        return true;
      }
      if (count < 0) {
        Report(true, i, "')' without a matching '('");
        return false;
      }
      break;
    default: break;
    }
  }
  Report(true, *index, "macro definition is never closed: missing ')'");
  return false;
}

// Parse something starting with a word; could be a entity or an property.
bool Worldfile::ParseTokenWord(int entity, int *index)
{
  const char *name = tokens[*index].value.c_str();

  for (int i = *index + 1; i < (int)this->tokens.size(); i++) {
    const CToken &token = tokens[i];

    switch (token.type) {
    case TokenComment: break;
    case TokenSpace: break;
    case TokenEOL: break;
    case TokenOpenEntity: return ParseTokenEntity(entity, index);
    case TokenNum:
    case TokenString:
    case TokenOpenTuple: return ParseTokenProperty(entity, index);
    case TokenWord:
      // most often an unquoted string: name robot1
      Report(true, i, "'%s' needs a value or '( ... )', but is followed by %s (strings need quotes: \"%s\")",
             name, Describe(i).c_str(), token.value.c_str());
      return false;
    default:
      Report(true, i, "'%s' needs a value or '( ... )', but is followed by %s", name,
             Describe(i).c_str());
      return false;
    }
  }
  Report(true, *index, "'%s' at the end of the file has no value", name);
  return false;
}

// Parse a entity from the token list.
bool Worldfile::ParseTokenEntity(int entity, int *index)
{
  const int name = *index;
  CMacro *macro = LookupMacro(GetTokenValue(name));
  int open = -1; // the '(' after the name, for "never closed"

  // If the entity name is a macro...
  if (macro) {
    // A macro defined in terms of itself, directly or through other
    // macros, would expand forever.
    for (const CMacro *m : macro_expansion)
      if (m == macro) {
        Report(true, macro->starttoken, "macro '%s' is defined in terms of itself",
               macro->macroname.c_str());
        return false;
      }

    const int nentity = this->entities.size();
    int mindex = macro->starttoken;
    macro_expansion.push_back(macro);
    expansion_sites.push_back(name);
    const bool expanded = ParseTokenEntity(entity, &mindex);
    macro_expansion.pop_back();
    expansion_sites.pop_back();
    if (!expanded)
      return false;
    entity = nentity;

    for (int i = *index + 1; i < (int)this->tokens.size(); i++) {
      const CToken &token = tokens[i];

      switch (token.type) {
      case TokenOpenEntity:
        if (open < 0)
          open = i;
        break;
      case TokenWord:
        if (!ParseTokenWord(entity, &i))
          return false;
        break;
      case TokenCloseEntity: *index = i; return true;
      case TokenComment: break;
      case TokenSpace: break;
      case TokenEOL: break;
      default:
        Report(true, i, "expected a property or model name inside '%s ( ... )', found %s",
               GetTokenValue(name), Describe(i).c_str());
        return false;
      }
    }
  }

  // If the entity name is not a macro...
  else {
    for (int i = *index + 1; i < (int)this->tokens.size(); i++) {
      const CToken &token = tokens[i];

      switch (token.type) {
      case TokenOpenEntity:
        if (open < 0)
          open = i;
        entity = AddEntity(entity, GetTokenValue(name));
        break;
      case TokenWord:
        if (!ParseTokenWord(entity, &i))
          return false;
        break;
      case TokenCloseEntity: *index = i; return true;
      case TokenComment: break;
      case TokenSpace: break;
      case TokenEOL: break;
      default:
        Report(true, i, "expected a property or model name inside '%s ( ... )', found %s",
               GetTokenValue(name), Describe(i).c_str());
        return false;
      }
    }
  }
  Report(true, open >= 0 ? open : name, "'(' after '%s' is never closed: missing ')'",
         GetTokenValue(name));
  return false;
}

// Parse an property from the token list.
bool Worldfile::ParseTokenProperty(int entity, int *index)
{
  CProperty *property(NULL);
  const int name(*index);

  for (int i = *index + 1; i < (int)this->tokens.size(); i++) {
    const CToken &token = tokens[i];

    switch (token.type) {
    case TokenNum:
    case TokenString:
      property = AddProperty(entity, name);
      AddPropertyValue(property, 0, i);
      *index = i;
      return true;
    case TokenOpenTuple:
      property = AddProperty(entity, name);
      if (!ParseTokenTuple(property, &i))
        return false;
      *index = i;
      return true;
    case TokenSpace: break;
    case TokenEOL:
    case TokenComment:
      Report(true, name, "the value of '%s' must be on the same line as its name",
             GetTokenValue(name));
      return false;
    default:
      Report(true, i, "unexpected %s after '%s'", Describe(i).c_str(), GetTokenValue(name));
      return false;
    }
  }
  return true;
}

// Parse a tuple: [ value value ... ]
bool Worldfile::ParseTokenTuple(CProperty *property, int *index)
{
  const int open = *index;
  for (unsigned int i = *index + 1, count = 0; i < this->tokens.size(); i++) {
    const CToken &token = tokens[i];

    switch (token.type) {
    case TokenNum:
    case TokenString:
      AddPropertyValue(property, count++, i);
      *index = i;
      break;
    case TokenCloseTuple: *index = i; return true;
    case TokenSpace: break;
    case TokenWord:
      Report(true, i, "unexpected %s in the values of '%s' (strings need quotes: \"%s\")",
             Describe(i).c_str(), property->name.c_str(), token.value.c_str());
      return false;
    case TokenEOL:
    case TokenComment:
      Report(true, open, "'[' of '%s' is not closed on its line: missing ']'",
             property->name.c_str());
      return false;
    default:
      Report(true, i, "unexpected %s in the values of '%s'", Describe(i).c_str(),
             property->name.c_str());
      return false;
    }
  }
  // At the end of the file. This has always been accepted, so only warn.
  Report(false, open, "'[' of '%s' is not closed: missing ']' at the end of the file",
         property->name.c_str());
  *index = this->tokens.size() - 1;
  return true;
}

///////
// Clear the macro list
void Worldfile::ClearMacros()
{
  macros.clear();
}

///////////////////////////////////////////////////////////////////////////
// Add a macro
void Worldfile::AddMacro(int nametoken, int starttoken, int endtoken)
{
  const char *macroname = GetTokenValue(nametoken);
  // The first definition of a name wins (as it always has); say so, since
  // a later definition being silently ignored is easy to miss.
  auto it = macros.find(macroname);
  if (it != macros.end()) {
    Report(false, nametoken, "macro '%s' is already defined at %s; this definition is ignored",
           macroname, Where(it->second.nametoken).c_str());
    return;
  }
  macros.insert(std::pair<std::string, CMacro>(
      macroname, CMacro(macroname, GetTokenValue(starttoken), tokens[nametoken].line, nametoken,
                        starttoken, endtoken)));
}

///////////////////////////////////////////////////////////////////////////
// Lookup a macro by name
// Returns -1 if there is no macro with this name.
Worldfile::CMacro *Worldfile::LookupMacro(const char *macroname)
{
  std::map<std::string, CMacro>::iterator it = macros.find(macroname);

  if (it == macros.end())
    return NULL;
  else
    return &it->second;
}

///////////////////////////////////////////////////////////////////////////
// Dump the macro list for debugging
void Worldfile::DumpMacros()
{
  printf("\n## begin macros\n");

  for (auto &kv : macros)
  // for (int i = 0; i < this->macro_count; i++)
  {
    CMacro *macro = &(kv.second); // this->macros + i;

    printf("## [%s][%s]", macro->macroname.c_str(), macro->entityname.c_str());
    for (int j = macro->starttoken; j <= macro->endtoken; j++) {
      if (this->tokens[j].type == TokenEOL)
        printf("[\\n]");
      else
        printf("[%s]", GetTokenValue(j));
    }
    printf("\n");
  }
  printf("## end macros\n");
}

///////////////////////////////////////////////////////////////////////////
// Clear the entity list
void Worldfile::ClearEntities()
{
  // free(this->entities);
  // this->entities = NULL;
  // this->entity_size = 0;
  // this->entity_count = 0;

  this->entities.clear();
}

///////////////////////////////////////////////////////////////////////////
// Add a entity
int Worldfile::AddEntity(int parent, const char *type)
{
  // if (this->entity_count >= this->entity_size)
  //   {
  //     this->entity_size += 100;
  //     this->entities = (CEntity*)
  // realloc(this->entities, this->entity_size * sizeof(this->entities[0]));
  //   }

  // int entity = this->entity_count;
  // this->entities[entity].parent = parent;
  // this->entities[entity].type = type;
  // this->entity_count++;

  this->entities.push_back(CEntity(parent, type));
  return (entities.size() - 1); // index of the new entity
}

///////////////////////////////////////////////////////////////////////////
// Get the number of entities
int Worldfile::GetEntityCount()
{
  return this->entities.size();
}

///////////////////////////////////////////////////////////////////////////
// Get a entity's parent entity
int Worldfile::GetEntityParent(int entity)
{
  if (entity < 0 || entity >= (int)this->entities.size())
    return -1;
  return this->entities[entity].parent;
}

///////////////////////////////////////////////////////////////////////////
// Get a entity (returns the entity type value)
const char *Worldfile::GetEntityType(int entity)
{
  if (entity < 0 || entity >= (int)this->entities.size())
    return NULL;
  return this->entities[entity].type.c_str();
}

///////////////////////////////////////////////////////////////////////////
// Lookup a entity number by type name
// Returns -1 if there is no entity with this type
int Worldfile::LookupEntity(const char *type)
{
  for (int entity = 0; entity < GetEntityCount(); entity++) {
    if (strcmp(GetEntityType(entity), type) == 0)
      return entity;
  }
  return -1;
}

///////////////////////////////////////////////////////////////////////////
// Dump the entity list for debugging
void Worldfile::DumpEntities()
{
  // One line per entity: ## [index][parent index][type]
  printf("\n## begin entities\n");
  for (size_t i = 0; i < entities.size(); i++)
    printf("## [%d][%d][%s]\n", (int)i, entities[i].parent, entities[i].type.c_str());
  printf("## end entities\n");
}

///////////////////////////////////////////////////////////////////////////
// Clear the property list
void Worldfile::ClearProperties()
{
  for (auto &kv : properties)
    delete kv.second;
  properties.clear();
  property_order.clear();
}

///////////////////////////////////////////////////////////////////////////
// Add an property
CProperty *Worldfile::AddProperty(int entity, int nametoken)
{
  const char *name = GetTokenValue(nametoken);
  const int line = tokens[nametoken].line;
  char key[128];
  snprintf(key, 127, "%d%s", entity, name);

  // A property defined again (e.g. a macro default overridden where the
  // macro is used, or the same name given twice) replaces the earlier
  // value. Reuse the existing object: replacing it leaked the old one.
  auto it = properties.find(key);
  if (it != properties.end()) {
    CProperty *property = it->second;
    property->values.clear();
    property->line = line;
    property->token = nametoken;
    property->used = false;
    return property;
  }

  CProperty *property = new CProperty(entity, name, line, nametoken);
  properties[key] = property;
  property_order.push_back(property);
  return property;
}

///////////////////////////////////////////////////////////////////////////
// Add an property value
void Worldfile::AddPropertyValue(CProperty *property, int index, int value_token)
{
  assert(property);

  // Set the relevant value

  if (index >= (int)property->values.size())
    property->values.resize(index + 1);

  property->values[index] = value_token;
}

///////////////////////////////////////////////////////////////////////////
// Get an property
CProperty *Worldfile::GetProperty(int entity, const char *name)
{
  // (There used to be a one-entry lookup cache here in function-static
  // variables, shared by every Worldfile: with two files loaded it could
  // return the other file's property, and a cached miss went stale when
  // the property was later added.)
  char key[128];
  snprintf(key, 127, "%d%s", entity, name);

  std::map<std::string, CProperty *>::iterator it = properties.find(key);
  return it == properties.end() ? NULL : it->second;
}

bool Worldfile::PropertyExists(int section, const char *token)
{
  return (bool)GetProperty(section, token);
}

///////////////////////////////////////////////////////////////////////////
// Set the value of an property
void Worldfile::SetPropertyValue(CProperty *property, int index, const char *value)
{
  assert(property);
  // printf( "property %s index %d values %d \n",
  //	  property->name.c_str(), index, (int)property->values.size() );

  assert(index >= 0 && index < (int)property->values.size());
  // Set the relevant value
  SetTokenValue(property->values[index], value);
}

///////////////////////////////////////////////////////////////////////////
// Get the value of an property
const char *Worldfile::GetPropertyValue(CProperty *property, int index)
{
  assert(property);
  property->used = true;
  // A property can have fewer values than asked for, e.g. "pose [ ]";
  // indexing past them was undefined behaviour (usually a crash).
  if (index < 0 || index >= (int)property->values.size()) {
    Report(true, property->token, "property '%s' has no value %d", property->name.c_str(), index);
    read_errors++;
    return NULL;
  }
  return GetTokenValue(property->values[index]);
}

///////////////////////////////////////////////////////////////////////////
// Dump the property list for debugging
void Worldfile::DumpProperties()
{
  // One line per property, in order of first definition:
  // ## [entity index][entity type][name][value]...
  // Values are read with GetTokenValue, not GetPropertyValue, so dumping
  // does not mark properties as used.
  printf("\n## begin properties\n");
  for (CProperty *property : property_order) {
    printf("## [%d][%s][%s]", property->entity, GetEntityType(property->entity),
           property->name.c_str());
    for (int token : property->values)
      printf("[%s]", GetTokenValue(token));
    printf("\n");
  }
  printf("## end properties\n");
}

///////////////////////////////////////////////////////////////////////////
// Read a string
const std::string Worldfile::ReadString(int entity, const char *name, const std::string &value)
{
  CProperty *property = GetProperty(entity, name);
  if (property == NULL)
    return value;
  const char *text = GetPropertyValue(property, 0);
  return text ? std::string(text) : value; // no value: already reported
}

///////////////////////////////////////////////////////////////////////////
// Write a string
void Worldfile::WriteString(int entity, const char *name, const std::string &value)
{
  CProperty *property = GetProperty(entity, name);
  if (property == NULL)
    return;
  SetPropertyValue(property, 0, value.c_str());
}

///////////////////////////////////////////////////////////////////////////
// Read an int
bool Worldfile::ParseNumber(CProperty *property, int index, bool integer, double &out)
{
  const char *text = GetPropertyValue(property, index);
  if (text == NULL) // no such value; already reported
    return false;
  char *end = NULL;
  const double number = integer ? (double)strtol(text, &end, 10) : strtod(text, &end);

  if (end == text) { // no number at all: atoi/atof used to read this as 0
    Report(true, property->values[index], "property '%s' should be a number, but is \"%s\"",
           property->name.c_str(), text);
    read_errors++;
    return false;
  }

  while (isspace((unsigned char)*end))
    ++end;
  if (*end)
    Report(false, property->values[index], "property '%s' is \"%s\"; using %g and ignoring the rest",
           property->name.c_str(), text, number);

  out = number;
  return true;
}

int Worldfile::ReadInt(int entity, const char *name, int value)
{
  CProperty *property = GetProperty(entity, name);
  if (property == NULL)
    return value;
  double number;
  return ParseNumber(property, 0, true, number) ? (int)number : value;
}

///////////////////////////////////////////////////////////////////////////
// Write an int
void Worldfile::WriteInt(int entity, const char *name, int value)
{
  char default_str[64];
  snprintf(default_str, sizeof(default_str), "%d", value);
  WriteString(entity, name, default_str);
}

///////////////////////////////////////////////////////////////////////////
// Write a float
void Worldfile::WriteFloat(int entity, const char *name, double value)
{
  // compact zeros make the file more readable
  if (fabs(value) < 0.001) // nearly 0
    WriteString(entity, name, "0");
  else {
    char default_str[64];
    snprintf(default_str, sizeof(default_str), "%.3f", value);
    WriteString(entity, name, default_str);
  }
}

///////////////////////////////////////////////////////////////////////////
// Read a float
double Worldfile::ReadFloat(int entity, const char *name, double value)
{
  CProperty *property = GetProperty(entity, name);
  if (property == NULL)
    return value;
  double number;
  return ParseNumber(property, 0, false, number) ? number : value;
}

///////////////////////////////////////////////////////////////////////////
// Read a file name
// Always returns an absolute path.
// If the filename is entered as a relative path, we prepend
// the world files path to it.
// Known bug: will leak memory everytime it is called (but its not called often,
// so I cant be bothered fixing it).
const char *Worldfile::ReadFilename(int entity, const char *name, const char *value)
{
  CProperty *property = GetProperty(entity, name);
  if (property == NULL)
    return value;
  const char *filename = GetPropertyValue(property, 0);
  if (filename == NULL) // no value; already reported
    return value;

  if (filename[0] == '/' || filename[0] == '~')
    return filename;

  else if (this->filename[0] == '/' || this->filename[0] == '~') {
    // Note that dirname() modifies the contents, so
    // we need to make a copy of the filename.
    // There's no bounds-checking, but what the heck.
    char *tmp = strdup(this->filename.c_str());
    char *fullpath = new char[PATH_MAX];
    memset(fullpath, 0, PATH_MAX);
    strcat(fullpath, dirname(tmp));
    strcat(fullpath, "/");
    strcat(fullpath, filename);
    assert(strlen(fullpath) + 1 < PATH_MAX);
    if (tmp)
      free(tmp);
    return fullpath;
  } else {
    // Prepend the path
    // Note that dirname() modifies the contents, so
    // we need to make a copy of the filename.
    // There's no bounds-checking, but what the heck.
    char *tmp = strdup(this->filename.c_str());
    char *fullpath = new char[PATH_MAX];
    char *dummy = getcwd(fullpath, PATH_MAX);
    if (!dummy) {
      PRINT_ERR2("unable to get cwd %d: %s", errno, strerror(errno));
      if (fullpath)
        delete[] fullpath;
      if (tmp)
        free(tmp);
      return value;
    }

    strcat(fullpath, "/");
    strcat(fullpath, dirname(tmp));
    strcat(fullpath, "/");
    strcat(fullpath, filename);
    assert(strlen(fullpath) + 1 < PATH_MAX);
    free(tmp);

    return fullpath;
  }
}

///////////////////////////////////////////////////////////////////////////
// Read a series of floats from a tuple (experimental)
int Worldfile::ReadTuple(const int entity, const char *name, const unsigned int first,
                         const unsigned int count, const char *format, ...)
{
  CProperty *property = GetProperty(entity, name);
  if (property == NULL)
    return 0;

  // Errors are reported and counted, and the outputs left unchanged; this
  // used to exit(-1), killing whatever program was using libstage.
  if (property->values.size() < first + count) {
    Report(true, property->token, "property '%s' needs at least %u values, but has %u", name,
           first + count, (unsigned int)property->values.size());
    read_errors++;
    return 0;
  }

  if (strlen(format) != count) { // a bug in the caller, not the world file
    PRINT_ERR3("ReadTuple(\"%s\"): format string length %u does not match count %u", name,
               (unsigned int)strlen(format), count);
    read_errors++;
    return 0;
  }

  va_list args;
  va_start(args, format);

  // Every output pointer is fetched with va_arg even if its value is bad,
  // to keep the remaining arguments in step.
  for (unsigned int i = 0; i < count; i++) {
    const int index = first + i;
    double number;

    switch (format[i]) {
    case 'i': { // signed integer
      int *out = va_arg(args, int *);
      if (ParseNumber(property, index, true, number))
        *out = (int)number;
    } break;

    case 'u': { // unsigned integer
      unsigned int *out = va_arg(args, unsigned int *);
      if (ParseNumber(property, index, true, number))
        *out = (unsigned int)(int)number;
    } break;

    case 'f': { // float
      double *out = va_arg(args, double *);
      if (ParseNumber(property, index, false, number))
        *out = number;
    } break;

    case 'l': { // length
      double *out = va_arg(args, double *);
      if (ParseNumber(property, index, false, number))
        *out = number * unit_length;
    } break;

    case 'a': { // angle
      double *out = va_arg(args, double *);
      if (ParseNumber(property, index, false, number))
        *out = number * unit_angle;
    } break;

    case 's': // string
      *va_arg(args, char **) = strdup(GetPropertyValue(property, index));
      break;

    default:
      PRINT_ERR3("Unknown format character %c in string %s loading %s", format[i], format, name);
    }
  }

  va_end(args);

  return count;
}

///////////////////////////////////////////////////////////////////////////
// Write a series of floats to a tuple (experimental)
void Worldfile::WriteTuple(const int entity, const char *name, const unsigned int first,
                           const unsigned int count, const char *format, ...)
{
  CProperty *property = GetProperty(entity, name);
  if (property == NULL)
    return;

  if (property->values.size() < first + count) {
    PRINT_ERR4("Worldfile: reading tuple \"%s\" index %u to %d - tuple has "
               "length %u\n",
               name, first, int(first + count) - 1,
               static_cast<unsigned int>(property->values.size()));
    exit(-1);
  }

  if (strlen(format) != count) {
    PRINT_ERR2("format string length %u does not match argument count %u",
               (unsigned int)strlen(format), count);
    exit(-1);
  }

  char buf[2048];
  buf[0] = 0;

  va_list args;
  va_start(args, format);

  for (unsigned int i = 0; i < count; i++) {
    switch (format[i]) {
    case 'i': // integer
      snprintf(buf, sizeof(buf), "%d", va_arg(args, int));
      break;

    case 'u': // unsigned integer
      snprintf(buf, sizeof(buf), "%u", va_arg(args, unsigned int));
      break;

    case 'f': // float
      snprintf(buf, sizeof(buf), "%.3f", va_arg(args, double));
      break;

    case 'l': // length
      snprintf(buf, sizeof(buf), "%.3f", va_arg(args, double) / unit_length);
      break;

    case 'a': // angle
      snprintf(buf, sizeof(buf), "%.3f", va_arg(args, double) / unit_angle);
      break;

    case 's': // string
      strncpy(buf, va_arg(args, char *), sizeof(buf));
      buf[sizeof(buf) - 1] = 0; // force zero terminator
      break;

    default:
      PRINT_ERR3("Unknown format character %c in string %s loading %s", format[i], format, name);
      exit(-1);
    }

    // printf( "writing %s %d %s\n", name, first+i, buf );
    SetPropertyValue(property, first + i, buf);
  }

  va_end(args);
}
