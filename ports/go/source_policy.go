// Trusted host-side policy for the single-file ALTOS Go build.
package main

import (
 "fmt"
 "go/parser"
 "go/token"
 "os"
 "regexp"
 "strconv"
 "strings"
)

var importPath = regexp.MustCompile("^[a-zA-Z0-9_]+(/[a-zA-Z0-9_]+)*$")

func check(file string) error {
 ast, err := parser.ParseFile(token.NewFileSet(), file, nil, parser.ParseComments)
 if err != nil { return err }
 if ast.Name.Name != "main" { return fmt.Errorf("expected package main") }
 for _, item := range ast.Imports {
  path, err := strconv.Unquote(item.Path.Value)
  if err != nil || !importPath.MatchString(path) || path == "C" || path == "embed" {
   return fmt.Errorf("unsupported Go import %s", item.Path.Value)
  }
 }
 for _, group := range ast.Comments {
  for _, item := range group.List {
   c := strings.TrimSpace(item.Text)
   if c == "//go:noinline" { continue }
   if strings.HasPrefix(c, "//go:") || strings.HasPrefix(c, "//line ") ||
      strings.HasPrefix(c, "/*line ") || strings.HasPrefix(c, "// +build") ||
      strings.HasPrefix(c, "//export ") {
    return fmt.Errorf("unsupported Go compiler directive: %q", c)
   }
  }
 }
 return nil
}

func main() {
 if len(os.Args) != 3 || os.Args[1] != "--" { os.Exit(2) }
 if err := check(os.Args[2]); err != nil {
  fmt.Fprintln(os.Stderr, "ALTOS Go source policy:", err)
  os.Exit(1)
 }
}
