/*
 *  Stage : a multi-robot simulator.
 *  Copyright (C) 2001, 2002 Richard Vaughan, Andrew Howard and Brian Gerkey.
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
 * Author: Andrew Howard, Richard Vaughan
 * Date: 15 Nov 2001
 * CVS info: $Id$
 */

#ifndef WORLDFILE_HH
#define WORLDFILE_HH

#include <cstdio> // for FILE ops
#include <deque>
#include <istream>
#include <map>
#include <string>
#include <stdint.h> // for portable int types eg. uint32_t
#include <vector>

namespace Stg {

/// Property class
class CProperty {
public:
  /// Index of entity this property belongs to
  int entity;

  /// Name of property
  std::string name;

  /// A list of token indexes
  std::vector<int> values;

  /// Line this property came from
  int line;

  /// Flag set if property has been used
  bool used;

  /// Index of the token holding the property's name (for messages)
  int token;

  CProperty(int entity, const char *name, int line, int token = -1)
      : entity(entity), name(name), values(), line(line), used(false), token(token)
  {
  }
};

// Class for loading/saving world file.  This class hides the syntax
// of the world file and provides an 'entity.property = value' style
// interface.  Global settings go in entity 0; every other entity
// refers to a specific entity.  Parent/child relationships are
// encoded in the form of entity/subentity relationships.
class Worldfile {
  // Standard constructors/destructors
public:
  Worldfile();

public:
  ~Worldfile();

  // Read a whole file into text. If it isn't found as given, look for its
  // basename in each STAGEPATH directory (thanks to Douglas S. Blank
  // <dblank@brynmawr.edu>). resolved is the path actually opened.
protected:
  bool ReadSource(const std::string &path, std::string &resolved, std::string &text);

  // Load world from file
public:
  bool Load(const std::string &filename);

protected:
  bool LoadCommon();

public:
  /** True if the last Load() found the global "test" property: the file
      was parsed and its contents dumped, but it is not meant to be run, so
      Load() returned false without anything having gone wrong. */
  bool IsTestFile() const { return test_file; }

private:
  bool test_file = false;

public:
  /** Number of errors found while reading property values (e.g. a tuple
      with too few values) since the last Load(). The Read functions report
      each one and return a default rather than exiting; World::Load checks
      this count and fails the load if it is non-zero. */
  int ReadErrorCount() const { return read_errors; }

  /** Report an error about an entity (at the first of its properties, if
      it has any) and count it, so World::Load fails. For problems found by
      models while loading, e.g. a model that can't work in this mode. */
  void ReportError(int entity, const char *message);

private:
  int read_errors = 0;

  /** Read value [index] of a property as a number (an int if integer is
      true, else a double) into out. A value with no number at all is
      reported, counted in read_errors, and returns false, leaving out
      unchanged. A number followed by other text uses the number, as atof
      and atoi do, with a warning. */
  bool ParseNumber(CProperty *property, int index, bool integer, double &out);

public:
  bool Load(std::istream &world_content, const std::string &filename = std::string());

  // Save world into named file
public:
  bool Save(const std::string &filename);

  /** Mark a property, or every property of an entity and its descendants,
      as used, so WarnUnused() doesn't report it. For settings that are
      only read in some modes (e.g. GUI settings in a run without a GUI). */
public:
  void MarkUsed(int entity, const char *name);
  void MarkUsed(int entity);

  // Check for unused properties and print warnings
public:
  bool WarnUnused();

  // Read a string
public:
  const std::string ReadString(int entity, const char *name, const std::string &value);

  // Write a string
public:
  void WriteString(int entity, const char *name, const std::string &value);

  // Read an integer
public:
  int ReadInt(int entity, const char *name, int value);

  // Write an integer
public:
  void WriteInt(int entity, const char *name, int value);

  // Read a float
public:
  double ReadFloat(int entity, const char *name, double value);

  // Write a float
public:
  void WriteFloat(int entity, const char *name, double value);

  // Read a length (includes unit conversion)
public:
  double ReadLength(int entity, const char *name, double value)
  {
    return (ReadFloat(entity, name, value / unit_length) * unit_length);
  }

  // Write a length (includes units conversion)
public:
  void WriteLength(int entity, const char *name, double value);

  // Read an angle (includes unit conversion)
public:
  double ReadAngle(int entity, const char *name, double value)
  {
    return (ReadFloat(entity, name, value / unit_angle) * unit_angle);
  }

  // Read a boolean
  // REMOVE? public: bool ReadBool(int entity, const char *name, bool value);

  // Read a color (includes text to RGB conversion)
public:
  uint32_t ReadColor(int entity, const char *name, uint32_t value);

  // Read a file name.  Always returns an absolute path.  If the
  // filename is entered as a relative path, we prepend the world
  // files path to it.
public:
  const char *ReadFilename(int entity, const char *name, const char *value);

  // Read a series of values from a tuplee
public:
  int ReadTuple(const int entity, const char *name, const unsigned int first,
                const unsigned int num, const char *format, ...);

  // Write a series of values to a tuple
public:
  void WriteTuple(const int entity, const char *name, const unsigned int first,
                  const unsigned int count, const char *format, ...);

  ////////////////////////////////////////////////////////////////////////////
  // Private methods used to load stuff from the world file

  // Split source file [source] into tokens, appending them to the token
  // list. include is 0 for the world file, >0 for (nested) include files.
private:
  bool LoadTokens(int source, int include);

  // Called with pos just after the word "include": read the file name, then
  // the included file's tokens, then skip the rest of the include line.
private:
  bool LoadTokenInclude(int source, int include, size_t &pos, int &line, size_t &line_start);

  // Report an error or warning at a position in a source file, quoting the
  // line with a caret under the column, and saying where the file was
  // included from and which macros were being expanded.
private:
  void ReportAt(bool error, int source, int line, int col, const std::string &message);

  // Report an error or warning at a token (printf-style message)
private:
  void Report(bool error, int token, const char *format, ...)
#ifdef __GNUC__
      __attribute__((format(printf, 4, 5)))
#endif
      ;

  // "file:line:col" of a token
private:
  std::string Where(int token) const;

  // A short description of a token for messages, e.g. "the number 5"
private:
  std::string Describe(int token) const;

  // Save tokens to a file.
private:
  bool SaveTokens(FILE *file);

  // Clear the token list
private:
  void ClearTokens();

  // Add a token to the token list
private:
  void AddToken(int type, const std::string &value, int include, int source, int line, int col);

  // Set a token in the token list
private:
  bool SetTokenValue(int index, const char *value);

  // Get the value of a token
private:
  const char *GetTokenValue(int index);

  // Dump the token list (for debugging).
private:
  void DumpTokens();

  // Parse a line
private:
  bool ParseTokens();

  // Parse an include statement
private:
  bool ParseTokenInclude(int *index);

  // Parse a macro definition
private:
  bool ParseTokenDefine(int *index);

  // Parse an word (could be a entity or an property) from the token list.
private:
  bool ParseTokenWord(int entity, int *index);

  // Parse a entity from the token list.
private:
  bool ParseTokenEntity(int entity, int *index);

  // Parse an property from the token list.
private:
  bool ParseTokenProperty(int entity, int *index);

  // Parse a tuple.
private:
  bool ParseTokenTuple(CProperty *property, int *index);

  // Clear the macro list
private:
  void ClearMacros();

  // Add a macro
private:
  void AddMacro(int nametoken, int starttoken, int endtoken);

  // Lookup a macro by name

  // Returns a pointer to a macro with this name, or NULL if there is none..
  class CMacro;

private:
  CMacro *LookupMacro(const char *macroname);

  // Dump the macro list for debugging
private:
  void DumpMacros();

  // Clear the entity list
private:
  void ClearEntities();

  // Add a entity
private:
  int AddEntity(int parent, const char *type);

  // Get the number of entities.
public:
  int GetEntityCount();

  // Get a entity (returns the entity type value)
public:
  const char *GetEntityType(int entity);

  // Lookup a entity number by type name
  // Returns -1 if there is entity with this type
public:
  int LookupEntity(const char *type);

  // Get a entity's parent entity.
  // Returns -1 if there is no parent.
public:
  int GetEntityParent(int entity);

  // Dump the entity list for debugging
private:
  void DumpEntities();

  // Clear the property list
private:
  void ClearProperties();

  // Add an property
private:
  CProperty *AddProperty(int entity, int nametoken);
  // Add an property value.
private:
  void AddPropertyValue(CProperty *property, int index, int value_token);

  // Get an property
public:
  CProperty *GetProperty(int entity, const char *name);

  // returns true iff the property exists in the file, so that you can
  // be sure that GetProperty() will work
  bool PropertyExists(int section, const char *token);

  // Set the value of an property.
private:
  void SetPropertyValue(CProperty *property, int index, const char *value);

  // Get the value of an property.
public:
  const char *GetPropertyValue(CProperty *property, int index);

  // Dump the property list for debugging
private:
  void DumpProperties();

  // Token types.
private:
  enum {
    TokenComment,
    TokenWord,
    TokenNum,
    TokenString,
    TokenOpenEntity,
    TokenCloseEntity,
    TokenOpenTuple,
    TokenCloseTuple,
    TokenSpace,
    TokenEOL
  };

  // Token structure.
private:
  class CToken {
  public:
    // Non-zero if token is from an include file.
    int include;

    // Token type (enumerated value).
    int type;

    // Token value
    std::string value;

    // Where it came from: index into sources, line and column (from 1)
    int source, line, col;

    CToken(int include, int type, const std::string &value, int source, int line, int col)
        : include(include), type(type), value(value), source(source), line(line), col(col)
    {
    }
  };

  // The world file and each file it includes, with its text kept for
  // quoting in messages. A deque, so references stay valid as includes
  // are added during tokenizing.
  class CSource {
  public:
    std::string name; // as given (world file) or as written in the include
    std::string text;
    int included_from; // index of the "include" token, or -1
    std::vector<size_t> line_starts; // filled on the first message about this file
  };

private:
  std::deque<CSource> sources;

  // A list of tokens loaded from the file.
  // Modified values are written back into the token list.
  // private: int token_size, token_count;
private:
  std::vector<CToken> tokens;

  // Private macro class
private:
  class CMacro {
  public:
    // Name of macro
    std::string macroname;

    // Name of entity
    std::string entityname;

    // Line the macro definition starts on.
    int line;

    // Token holding the macro's name in its definition
    int nametoken;

    // Range of tokens in the body of the macro definition.
    int starttoken, endtoken;

    CMacro(const char *macroname, const char *entityname, int line, int nametoken, int starttoken,
           int endtoken)
        : macroname(macroname), entityname(entityname), line(line), nametoken(nametoken),
          starttoken(starttoken), endtoken(endtoken)
    {
    }
  };

  // Macro table
private:
  std::map<std::string, CMacro> macros;

  // Macros currently being expanded, innermost last (to detect cycles),
  // and the token where each expansion was asked for (for messages)
private:
  std::vector<const CMacro *> macro_expansion;
  std::vector<int> expansion_sites;

  // Private entity class
private:
  class CEntity {
  public:
    // Parent entity
    int parent;

    // Type of entity (i.e. position, laser, etc).
    std::string type;

    CEntity(int parent, const char *type) : parent(parent), type(type) {}
  };

  // Entity list
private:
  std::vector<CEntity> entities;

  // Property list
private:
  std::map<std::string, CProperty *> properties;

  // The same properties in the order they were first defined (for dumps)
private:
  std::vector<CProperty *> property_order;

  // Name of the file we loaded
public:
  std::string filename;

  // Conversion units
public:
  double unit_length;

public:
  double unit_angle;
};
}

#endif
