if exists("b:current_syntax")
  finish
endif

syntax keyword ultravioletControl if else loop break continue return defer sync race async await yield
syntax keyword ultravioletDeclaration public internal private procedure record class modal enum state let var const using import extern derive
syntax keyword ultravioletOperator is as move unsafe shared unique
syntax keyword ultravioletConstant true false null
syntax keyword ultravioletPrimitive bool bytes char f32 f64 i8 i16 i32 i64 isize string u8 u16 u32 u64 usize
syntax match ultravioletType "\<[A-Z][A-Za-z0-9_]*\>"
syntax match ultravioletNumber "\<\%(0x[0-9A-Fa-f_]\+\|0b[01_]\+\|[0-9][0-9_]*\%(\.[0-9_]\+\)\?\)\>"
syntax region ultravioletString start=+"+ skip=+\\.+ end=+"+
syntax region ultravioletChar start=+'+ skip=+\\.+ end=+'+
syntax match ultravioletComment "//.*$"

highlight default link ultravioletControl Keyword
highlight default link ultravioletDeclaration Keyword
highlight default link ultravioletOperator Operator
highlight default link ultravioletConstant Constant
highlight default link ultravioletPrimitive Type
highlight default link ultravioletType Type
highlight default link ultravioletNumber Number
highlight default link ultravioletString String
highlight default link ultravioletChar Character
highlight default link ultravioletComment Comment

let b:current_syntax = "ultraviolet"
