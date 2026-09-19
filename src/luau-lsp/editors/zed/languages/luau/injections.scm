((comment) @injection.content
  (#set! injection.language "comment"))

((string
  start: _ @_start
  content: (string_content) @injection.content)
  (#match? @_start "^\\[=*\\[$")
  (#match? @injection.content "^\\r?\\n?[ \\t]*--!check\\b")
  (#set! injection.language "luau"))
