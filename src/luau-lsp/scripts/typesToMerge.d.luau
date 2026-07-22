--#region Helper types
type GenericFunction<A..., R...> = (A...) -> R...
type GenericScript = LocalScript | ModuleScript
type AnyFunction = <A..., R...>(A...) -> R...
type AnyTable = { [any]: any }
type AnyArray = { any }
type BuiltIn = nil | string | number | boolean
type BooleanNumber = number 
type Metamethods =
    "__index" |
    "__newindex" |
    "__call" |
    "__concat" |
    "__unm" |
    "__add" |
    "__sub" |
    "__mul" |
    "__div" |
    "__idiv" |
    "__mod" |
    "__pow" |
    "__tostring" |
    "__metatable" |
    "__eq" |
    "__lt" |
    "__le" |
    "__mode" |
    "__len" |
    "__iter" |
    "__namecall"
--#endregion
    
--#region Cache
type cache = {
    -- Checks whether an object is currently cached.
    iscached: (object: Instance) -> boolean,
    -- Invalidates the cache for the given object.
    invalidate: (object: Instance) -> (),
    -- Replaces a cached object with a new object.
    replace: (object: Instance, newObject: Instance) -> (),
}
declare cache: cache
--#endregion

--#region Closures
--[[
    Returns a `boolean` indicating whether the current function **was invoked from the executor's own thread**. This is useful for differentiating between your own calls and those made by the game.

    @return boolean -- whether the current function was invoked from the executor's own thread
]]
declare function checkcaller(): boolean

--[[
    Creates and returns a new function that has the exact same behaviour as the passed function.
    The cloned function should have the same environment as the original function.
    Any modification to the original function should not affect the clone.

    @param function_to_clone GenericFunction<A..., R...> -- The function to clone.
    @return GenericFunction<A..., R...> -- A new function with the same behaviour.
]]
declare function clonefunction<A..., R...>(function_to_clone: GenericFunction<A..., R...>): GenericFunction<A..., R...>

--[[
    Returns the hex-represented SHA384 hash of a provided function's instructions (code) and constants.
    Throws an error if called on a C closure.

    @param function_to_hash AnyFunction -- The function to retrieve the hash of.
    @return string -- The SHA384 hash of the function.
]]
declare function getfunctionhash(function_to_hash: AnyFunction): string

--[[
    Hooks a function with another function, returning the original unhooked function.
    The hook should not have more upvalues than the function you want to hook.

    @param function_to_hook GenericFunction<A..., R...> -- The function that will be hooked.
    @param hook GenericFunction<A..., R...> -- The function that will be used as a hook.
    @return GenericFunction<A..., R...> -- The original unhooked function.
]]
declare function hookfunction<A..., R...>(function_to_hook: GenericFunction<A..., R...>, hook: GenericFunction<A..., R...>): GenericFunction<A..., R...>

--[[
    Hooks a metamethod on an object. Internally uses hookfunction to hook specific metamethods.
    Takes any Luau object that can have a metatable, and attempts to hook the specified metamethod.

    @param object AnyTable | Instance -- The object which has a metatable.
    @param metamethod_name string -- The name of the metamethod to hook.
    @param hook GenericFunction<A..., R...> -- The function that will be used as a hook.
    @return GenericFunction<A..., R...> -- The original unhooked metamethod.
]]
declare function hookmetamethod<A..., R...>(object: AnyTable | Instance, metamethod_name: string, hook: GenericFunction<A..., R...>): GenericFunction<A..., R...>

--[[
    Checks whether a given function is a C closure or not.

    @param func AnyFunction -- The function to check.
    @return boolean -- Whether the function is a C closure.
]]
declare function iscclosure(func: AnyFunction): boolean

--[[
    Checks whether a given function is a closure of the executor.
    This also includes closures retrieved using getscriptclosure or loadstring.

    @param func AnyFunction -- The function to check.
    @return boolean -- Whether the function is an executor closure.
]]
declare function isexecutorclosure(func: AnyFunction): boolean

--[[
    Checks whether a given function is a Luau closure or not.

    @param func AnyFunction -- The function to check.
    @return boolean -- Whether the function is a Luau closure.
]]
declare function islclosure(func: AnyFunction): boolean

--[[
    Takes any Luau function and wraps it into a C closure.
    When the returned function is called, it invokes the original Luau closure with the provided arguments.
    The wrapped function must be yieldable. The returned function must have no upvalues.

    @param function_to_wrap GenericFunction<A..., R...> -- A function to be wrapped.
    @return GenericFunction<A..., R...> -- The wrapped C closure.
]]
declare function newcclosure<A..., R...>(function_to_wrap: GenericFunction<A..., R...>): GenericFunction<A..., R...>

--[[
    Creates a new Luau closure from a function. Similar to newcclosure but wraps into a Luau closure instead.

    @param function_to_wrap GenericFunction<A..., R...> -- A function to be wrapped.
    @return GenericFunction<A..., R...> -- The wrapped Luau closure.
]]
declare function newlclosure<A..., R...>(function_to_wrap: GenericFunction<A..., R...>): GenericFunction<A..., R...>

--[[
    Restores a hooked function back to the very first original function, even if it has been hooked multiple times.
    Throws an error if the requested function is not already hooked.

    @param functionToRestore AnyFunction -- The hooked function that you want to restore.
]]
declare function restorefunction(functionToRestore: AnyFunction): ()

--[[
    Sets whether a function's stack is hidden from debug functions.

    @param levelOrClosure number | AnyFunction -- The stack level or closure to modify.
    @param hidden boolean -- Whether to hide the stack.
]]
declare function setstackhidden(levelOrClosure: number | AnyFunction, hidden: boolean): ()

--[[
    Returns the name of the method that invoked the __namecall metamethod.
    Must be called from within a __namecall metatable hook, otherwise returns nil.

    @return string -- The name of the method being called.
]]
declare function getnamecallmethod(): string

--[[
    Sets the name of the method for the current __namecall invocation.

    @param method string -- The method name to set.
]]
declare function setnamecallmethod(method: string): ()

--#region oth
--[[
    Secure hooking library for C functions. Hooks run on separate threads to avoid detection.
]]
type oth = {
    --[[
        A secure version of hookfunction for C functions that works by running hook code on separate threads.
        When a hooked function is called, a new or cached hook thread is resumed with the hook and any passed
        arguments. The returned callback can be used to execute the original function on the original calling thread.
        @param cfunctionToHook GenericFunction<A..., R...> -- The C function to hook.
        @param hook GenericFunction<A..., R...> -- The hook function.
        @return GenericFunction<A..., R...> -- The original function caller.
    ]]
    hook: <A..., R...>(cfunctionToHook: GenericFunction<A..., R...>, hook: GenericFunction<A..., R...>) -> GenericFunction<A..., R...>,
    --[[
        Un-hooks a function hooked with oth.hook. The second parameter is not required if the function has only been hooked once.
        @param functionToRestore AnyFunction -- The function to un-hook.
        @return boolean -- Whether the un-hook succeeded.
    ]]
    unhook: (functionToRestore: AnyFunction) -> (),
    --[[
        Returns the original thread this hook comes from, or nil if the current thread is not a hook.
        @return thread? -- The original thread.
    ]]
    get_original_thread: () -> thread,
    --[[
        Returns true if the current thread is a hook thread.
        @return boolean -- Whether this is a hook thread.
    ]]
    is_hook_thread: () -> boolean,
    --[[
        Returns a function that can be used to call the original function in the context of a hook thread.
        Useful when a function is hooked multiple times and the callback from oth.hook executes the next
        hook in the chain instead of the original function.
        @param cfunctionToGetRootCallback GenericFunction<A..., R...> -- The hooked function.
        @return GenericFunction<A..., R...> -- The root callback.
    ]]
    get_root_callback: <A..., R...>(cfunctionToGetRootCallback: GenericFunction<A..., R...>) -> GenericFunction<A..., R...>,
}
declare oth: oth
--#endregion

--#region Console
--[[
    Clears all text from the console.
]]
declare function rconsoleclear(): ()

--[[
    Creates a new console window.
]]
declare function rconsolecreate(): ()

--[[
    Destroys the console window.
]]
declare function rconsoledestroy(): ()

--[[
    Reads a line of input from the console.

    @return string -- The input read from the console.
]]
declare function rconsoleinput(): string

--[[
    Prints text to the console.

    @param text string -- The text to print.
]]
declare function rconsoleprint(text: string): ()

--[[
    Sets the title of the console window.

    @param title string -- The title to set.
]]
declare function rconsolesettitle(title: string): ()
--#endregion

--#region Cryptography
--[[
    Cipher modes supported by crypt.encrypt and crypt.decrypt.
]]
type CryptCipherMode = "CBC" | "ECB" | "CTR" | "CFB" | "OFB" | "GCM"

--[[
    Hash algorithms supported by crypt.hash.
]]
type CryptHashAlgorithm = "sha384" | "sha512" | "md5" | "sha256" | "sha3-224" | "sha3-256" | "sha3-512"
type crypt = {
    --[[
        Decodes a Base64-encoded string back into its original form.
        Alias for the global base64decode function.
        @param data string -- The Base64-encoded string to decode.
        @return string -- The decoded string.
    ]]
    base64decode: (data: string) -> string,
    --[[
        Encodes a string with Base64 encoding.
        Alias for the global base64encode function.
        @param data string -- The string to encode.
        @return string -- The Base64-encoded string.
    ]]
    base64encode: (data: string) -> string,
    --[[
        Encrypts data using the specified cipher mode.
        @param data string -- The data to encrypt.
        @param key string -- The encryption key.
        @param iv string? -- Optional initialization vector.
        @param mode CryptCipherMode? -- Cipher mode (default: "CBC").
        @return (string, string) -- The encrypted data and IV.
    ]]
    encrypt: (data: string, key: string, iv: string?, mode: CryptCipherMode?) -> (string, string),
    --[[
        Decrypts data using the specified cipher mode.
        @param data string -- The data to decrypt.
        @param key string -- The decryption key.
        @param iv string -- The initialization vector.
        @param mode CryptCipherMode -- Cipher mode.
        @return string -- The decrypted data.
    ]]
    decrypt: (data: string, key: string, iv: string, mode: CryptCipherMode) -> string,
    --[[
        Generates a secure random byte string of the specified size.
        @param size number -- The number of bytes to generate.
        @return string -- The random bytes.
    ]]
    generatebytes: (size: number) -> string,
    --[[
        Generates a secure random key for encryption.
        @return string -- The generated key.
    ]]
    generatekey: () -> string,
    --[[
        Computes a cryptographic hash of the input data using the specified algorithm.
        @param data string -- The data to hash.
        @param algorithm CryptHashAlgorithm -- The hash algorithm to use.
        @return string -- The hash digest.
    ]]
    hash: (data: string, algorithm: CryptHashAlgorithm) -> string,
}
declare crypt: crypt

--[[
    Decodes a Base64-encoded string back into its original form.
    @param data string -- The Base64-encoded string to decode.
    @return string -- The decoded string.
]]
declare function base64decode(data: string): string

--[[
    Encodes a string with Base64 encoding.
    @param data string -- The string to encode.
    @return string -- The Base64-encoded string.
]]
declare function base64encode(data: string): string
--#endregion

--#region Debug
--[[
    Information about a function returned by debug.getinfo.
]]
type DebugInfo = {
    source: string,
    short_src: string,
    func: AnyFunction,
    what: "Lua" | "C",
    currentline: number,
    name: string,
    nups: number,
    numparams: number,
    is_vararg: BooleanNumber,
}
type debug = {
    --[[
        Returns the constant at the specified index from a Luau function.
        Throws an error if called on a C closure.
        @param func_or_level AnyFunction | number -- The Luau function or stack level.
        @param index number -- The position of the desired constant.
        @return BuiltIn -- The constant value, or nil if index is out of range.
    ]]
    getconstant: (func_or_level: AnyFunction | number, index: number) -> BuiltIn,
    --[[
        Returns a list of all constants used within a Luau function's bytecode.
        Throws an error if called on a C closure.
        @param func_or_level AnyFunction | number -- The Luau function or stack level.
        @return { BuiltIn } -- All constants in the function.
    ]]
    getconstants: (func_or_level: AnyFunction | number) -> { BuiltIn },
    --[[
        Returns a specific function prototype from a Luau function by index.
        Optionally returns active functions if activated is true.
        @param func_or_level AnyFunction | number -- The Luau function or stack level.
        @param index number -- The index of the prototype.
        @param activated true? -- If true, returns active function instances.
        @return AnyFunction | { AnyFunction } -- The proto or active functions.
    ]]
    getproto: ((func_or_level: AnyFunction | number, index: number, activated: true) -> { AnyFunction }) &
              ((func_or_level: AnyFunction | number, index: number, activated: false?) -> AnyFunction),
    --[[
        Returns all function prototypes defined within the specified Luau function.
        Throws an error if called on a C closure.
        @param func_or_level AnyFunction | number -- The Luau function or stack level.
        @return { AnyFunction } -- All function prototypes.
    ]]
    getprotos: (func_or_level: AnyFunction | number) -> { AnyFunction },
    --[[
        Retrieves values from the stack at the specified call level.
        @param level number -- The stack level to inspect (1 is current function).
        @param index number? -- Optional specific slot to read.
        @return any | AnyArray -- A single value or list of values.
    ]]
    getstack: (level: number, index: number?) -> any | AnyArray,
    --[[
        Returns the upvalue at the specified index from a Luau function's closure.
        Throws an error if called on a C closure.
        @param func_or_level AnyFunction | number -- The function or stack level.
        @param index number -- The position of the upvalue.
        @return any -- The upvalue value.
    ]]
    getupvalue: (func_or_level: AnyFunction | number, index: number) -> any,
    --[[
        Returns a list of all upvalues captured by a Luau function.
        Throws an error if called on a C closure.
        @param func_or_level AnyFunction | number -- The function or stack level.
        @return AnyArray? -- Array of upvalues, or empty table if none.
    ]]
    getupvalues: (func_or_level: AnyFunction | number) -> AnyArray?,
    --[[
        Modifies a constant at the specified index in a Luau function's bytecode.
        Throws an error if called on a C closure.
        @param func_or_level AnyFunction | number -- The function or stack level.
        @param index number -- The position of the constant to change.
        @param value BuiltIn -- The new constant value.
    ]]
    setconstant: (func_or_level: AnyFunction | number, index: number, value: BuiltIn) -> (),
    --[[
        Replaces a value in a specified stack frame.
        @param level number -- The stack level to target (1 is current).
        @param index number -- The slot in the stack frame to replace.
        @param value any -- The new value to assign.
    ]]
    setstack: (level: number, index: number, value: any) -> (),
    --[[
        Replaces an upvalue at the specified index in a Luau function.
        Throws an error if called on a C closure.
        @param func_or_level AnyFunction | number -- The function or stack level.
        @param index number -- The index of the upvalue to replace.
        @param value any -- The new value to assign.
    ]]
    setupvalue: (func_or_level: AnyFunction | number, index: number, value: any) -> (),

    --[[
        Alias for getrawmetatable. Returns the raw metatable of an object, bypassing __metatable.
        @param object any -- The object whose metatable to retrieve.
        @return AnyTable? -- The raw metatable, or nil.
    ]]
    getmetatable: (object: any) -> AnyTable?,
    --[[
        Alias for setrawmetatable. Forcibly sets the metatable of a value, bypassing __metatable.
        @param object any -- The value whose metatable to overwrite.
        @param metatable AnyTable -- The new metatable.
    ]]
    setmetatable: (object: any, metatable: AnyTable) -> (),

    getinfo: (func_or_level: AnyFunction | number) -> DebugInfo,
}
declare debug: debug & typeof(debug)
--#endregion

--#region Drawing
--[[
    Base type for all Drawing objects. Drawing objects are client-only graphical primitives that do not interact with the 3D world.
]]
declare extern type DrawingObject with
    -- Whether the object is rendered. Defaults to false.
    Visible: boolean
    -- Render order; higher values appear on top.
    ZIndex: number
    -- Translucency, where 1 is fully transparent and 0 is fully visible.
    Transparency: number
    -- The color of the drawing.
    Color: Color3
    -- Whether the drawing object still exists.
    __OBJECT_EXISTS: boolean
    -- Permanently removes the drawing from view.
    function Remove(self)
    -- Permanently removes the drawing from view.
    function Destroy(self)
end

--[[
    A line drawing object.
]]
declare extern type DrawingLine extends DrawingObject with
    -- Width of the line.
    Thickness: number
    -- Start position of the line.
    From: Vector2
    -- End position of the line.
    To: Vector2
end

--[[
    A text drawing object.
]]
declare extern type DrawingText extends DrawingObject with
    -- The text content to render.
    Text: string
    -- Size of the text.
    Size: number
    -- Whether to horizontally center the text.
    Center: boolean
    -- Whether to draw an outline.
    Outline: boolean
    -- Outline color.
    OutlineColor: Color3
    -- Top-left corner position.
    Position: Vector2
    -- Computed text size (read-only).
    TextBounds: Vector2 
end

--[[
    An image drawing object.
]]
declare extern type DrawingImage extends DrawingObject with
    -- Raw image byte string (e.g. from readfile).
    Data: string 
    -- Size of the rendered image.
    Size: Vector2
    -- Top-left corner position.
    Position: Vector2
    -- Amount of corner rounding.
    Rounding: number
end

--[[
    A circle drawing object.
]]
declare extern type DrawingCircle extends DrawingObject with
    -- Outline thickness (if not filled).
    Thickness: number
    -- Number of sides used to approximate the circle.
    NumSides: number
    -- Radius of the circle.
    Radius: number
    -- Whether the circle is filled.
    Filled: boolean
    -- Center point of the circle.
    Position: Vector2
end

--[[
    A square/rectangle drawing object.
]]
declare extern type DrawingSquare extends DrawingObject with
    -- Outline thickness (if not filled).
    Thickness: number
    -- Size of the rectangle.
    Size: Vector2
    -- Top-left corner position.
    Position: Vector2
    -- Whether the square is filled.
    Filled: boolean
end

--[[
    A quadrilateral drawing object.
]]
declare extern type DrawingQuad extends DrawingObject with
    -- Outline thickness (if not filled).
    Thickness: number
    -- First point.
    PointA: Vector2
    -- Second point.
    PointB: Vector2
    -- Third point.
    PointC: Vector2
    -- Fourth point.
    PointD: Vector2
    -- Whether the quad is filled.
    Filled: boolean
end

--[[
    A triangle drawing object.
]]
declare extern type DrawingTriangle extends DrawingObject with
    -- Outline thickness (if not filled).
    Thickness: number
    -- First point.
    PointA: Vector2
    -- Second point.
    PointB: Vector2
    -- Third point.
    PointC: Vector2
    -- Whether the triangle is filled.
    Filled: boolean
end

--[[
    Font identifiers available for DrawingText objects.
]]
type DrawingFonts = {
    UI: number,
    System: number,
    Plex: number,
    Monospace: number,
}

--[[
    Valid type names for Drawing.new().
]]
export type DrawingNewTypes = "Line" | "Text" | "Image" | "Circle" | "Square" | "Quad" | "Triangle"

--[[
    Overloaded function type for Drawing.new() that returns the correct object type per input.
]]
export type DrawingNewFunction =
    (("Line") -> DrawingLine)
    & (("Text") -> DrawingText)
    & (("Image") -> DrawingImage)
    & (("Circle") -> DrawingCircle)
    & (("Square") -> DrawingSquare)
    & (("Quad") -> DrawingQuad)
    & (("Triangle") -> DrawingTriangle)

--[[
    The Drawing library for creating client-side 2D render objects.
]]
export type Drawing = {
    Fonts: DrawingFonts,
    new: DrawingNewFunction
}
declare Drawing: Drawing

--[[
    Removes all active drawing objects created with Drawing.new.
]]
declare function cleardrawcache(): ()

--[[
    Retrieves the value of a property from a Drawing object.
    Behaves identically to object[property] but allows dynamic property names.
    @param drawing DrawingObject -- A valid Drawing object.
    @param property string -- The name of the property to retrieve.
    @return any -- The property value.
]]
declare function getrenderproperty(drawing: DrawingObject, property: string): any

--[[
    Checks whether a given value is a valid Drawing object.
    @param object any -- The value to check.
    @return boolean -- Whether the value is a Drawing object.
]]
declare function isrenderobj(object: any): boolean

--[[
    Assigns a value to a property of a Drawing object.
    Behaves identically to object[property] = value but allows dynamic property names.
    @param drawing DrawingObject -- A valid Drawing object.
    @param property string -- The name of the property to assign.
    @param value any -- The value to assign.
]]
declare function setrenderproperty(drawing: DrawingObject, property: string, value: any): ()
--#endregion

--#region Environment
--[[
    Options for filtering functions with filtergc.
]]
type FunctionFilterOptions = {
    -- Filter by function name.
    Name: string?,
    -- If true, skips executor-created functions (default: true).
    IgnoreExecutor: boolean?,
    -- Filter by function hash.
    Hash: string?,
    -- Match by constants in the function.
    Constants: AnyArray?,
    -- Match by upvalues in the function.
    Upvalues: AnyArray?,
}

--[[
    Options for filtering tables with filtergc.
]]
type TableFilterOptions = {
    -- Match tables containing all specified keys.
    Keys: AnyArray?,
    -- Match tables containing all specified values.
    Values: AnyArray?,
    -- Match tables containing all key-value pairs.
    KeyValuePairs: AnyTable?,
    -- Match tables whose metatable matches.
    Metatable: any?,
}

--[[
    Returns a list of non-dead garbage-collectable values (functions, userdatas, and optionally tables).
    @param include_tables false? -- If true, also includes tables in the result (default: false).
    @return AnyArray -- List of garbage-collectable objects.
]]
declare getgc:
    ((include_tables: false?) -> AnyArray)
    & ((include_tables: true) -> { any | AnyArray })

--[[
    Returns the executor's global environment table, shared across all executor-made threads.
    This environment is writable and persistent during the session.
    @return AnyTable -- The executor's global environment.
]]
declare function getgenv(): AnyTable

--[[
    Returns the Luau registry table containing internal references like threads, functions, and userdata.
    @return AnyArray -- The registry table.
]]
declare function getreg(): AnyArray

--[[
    Returns the Roblox global environment used by the entire game.
    Changes to this environment will affect the executor environment as well.
    @return AnyTable -- The Roblox global environment.
]]
declare function getrenv(): AnyTable

--[[
    Filters garbage-collected values by type and options.
    Returns matching functions or tables, optionally returning a single result.
    @param filter_type "function" | "table" -- The type to filter for.
    @param filter_options FunctionFilterOptions | TableFilterOptions -- The filter criteria.
    @param return_one boolean? -- If true, returns a single value instead of an array.
    @return AnyFunction? | { AnyFunction } | AnyTable? | { AnyTable } -- Filtered results.
]]
declare filtergc: (
    (filter_type: "table", filter_options: TableFilterOptions, return_one: true) -> AnyTable?
) & (
    (filter_type: "table", filter_options: TableFilterOptions, return_one: false?) -> { AnyTable }
) & (
    (filter_type: "function", filter_options: FunctionFilterOptions, return_one: true) -> AnyFunction?
) & (
    (filter_type: "function", filter_options: FunctionFilterOptions, return_one: false?) -> { AnyFunction }
)
--#endregion

--#region Filesystem
--[[
    Appends string content to the end of a file. Creates the file if it doesn't exist.
    @param path string -- The file path to append to.
    @param contents string -- The content to add.
]]
declare function appendfile(path: string, contents: string): ()

--[[
    Deletes the file at the specified path if it exists.
    @param path string -- The path of the file to delete.
]]
declare function delfile(path: string): ()

--[[
    Deletes the folder at the specified path if it exists.
    @param path string -- The path of the folder to delete.
]]
declare function delfolder(path: string): ()

--[[
    Returns a content ID (rbxasset://) for a local file, usable in Roblox APIs for loading assets.
    @param path string -- The file path to convert into an asset ID.
    @return string -- The content ID for the asset.
]]
declare function getcustomasset(path: string): string

--[[
    Checks whether a given path exists and refers to a file.
    @param path string -- The path to check.
    @return boolean -- Whether the path is a file.
]]
declare function isfile(path: string): boolean

--[[
    Checks whether a given path exists and refers to a folder.
    @param path string -- The path to check.
    @return boolean -- Whether the path is a folder.
]]
declare function isfolder(path: string): boolean

--[[
    Returns an array of filenames within the specified directory.
    @param path string -- The directory to scan.
    @return { string } -- Array of file/folder names.
]]
declare function listfiles(path: string): { string }

--[[
    Compiles and returns Luau source from a file as a runnable function.
    Throws an error on syntax errors (unlike loadstring).
    @param path string -- The path to the file to load.
    @return (AnyFunction?, string?) -- The compiled function, or nil and error message.
]]
declare function loadfile(path: string): (AnyFunction?, string?)

--[[
    Creates a folder at the specified path if it doesn't already exist.
    @param path string -- The folder path to create.
]]
declare function makefolder(path: string): ()

--[[
    Reads and returns the contents of a file. Errors if the file doesn't exist.
    @param path string -- The file path to read from.
    @return string -- The file contents.
]]
declare function readfile(path: string): string

--[[
    Writes data to a file, overwriting any existing content.
    @param path string -- The file path to write to.
    @param data string -- The data to write.
]]
declare function writefile(path: string, data: string): ()

--[[
    Loads and executes a file. Equivalent to loadfile(path)().
    @param path string -- The path to the file to execute.
]]
declare function dofile(path: string): ()
--#endregion

--#region Input
--[[
    Checks whether the Roblox window is currently active/focused.
    @return boolean -- Whether Roblox is the active window.
]]
declare function isrbxactive(): boolean

--[[
    Simulates a left mouse button click (press + release).
]]
declare function mouse1click(): ()

--[[
    Simulates a left mouse button press (without release).
]]
declare function mouse1press(): ()

--[[
    Simulates a left mouse button release.
]]
declare function mouse1release(): ()

--[[
    Simulates a right mouse button click (press + release).
]]
declare function mouse2click(): ()

--[[
    Simulates a right mouse button press (without release).
]]
declare function mouse2press(): ()

--[[
    Simulates a right mouse button release.
]]
declare function mouse2release(): ()

--[[
    Moves the mouse cursor to an absolute screen position.
    @param x number -- The x-coordinate.
    @param y number -- The y-coordinate.
]]
declare function mousemoveabs(x: number, y: number): ()

--[[
    Moves the mouse cursor relative to its current position.
    @param x number -- The relative x offset.
    @param y number -- The relative y offset.
]]
declare function mousemoverel(x: number, y: number): ()

--[[
    Simulates a mouse scroll event.
    @param pixels number -- The number of pixels to scroll (positive = down, negative = up).
]]
declare function mousescroll(pixels: number): ()
--#endregion

--#region Instances
--[[
    Returns a reference clone of an Instance. The returned object behaves identically
    but is not strictly equal (==) to the original. Useful for avoiding weak-table style detections.
    @param object T & Instance -- The Instance to clone a reference from.
    @return T -- A reference clone of the instance.
]]
declare function cloneref<T>(object: T & Instance): T

--[[
    Checks if two Instance references refer to the same object.
    Primarily used for instances which have been cloneref'd, where == fails.
    @param object1 Instance -- The first Instance to compare.
    @param object2 Instance -- The second Instance to compare.
    @return boolean -- Whether the instances are equal.
]]
declare function compareinstances(object1: Instance, object2: Instance): boolean

--[[
    Triggers a ClickDetector event. By default, fires the MouseClick event.
    @param object ClickDetector -- The ClickDetector to trigger.
    @param distance number? -- Distance from which the click is simulated (default: infinite).
    @param event ("MouseClick" | "MouseHoverEnter" | "MouseHoverLeave" | "RightMouseClick")? -- The event to trigger (default: "MouseClick").
]]
declare function fireclickdetector(object: ClickDetector, distance: number?, event: ("MouseClick" | "MouseHoverEnter" | "MouseHoverLeave" | "RightMouseClick")?): ()

--[[
    Instantly triggers a ProximityPrompt, bypassing its HoldDuration and activation distance.
    @param object ProximityPrompt -- The ProximityPrompt to trigger.
]]
declare function fireproximityprompt(object: ProximityPrompt): ()

--[[
    Simulates a physical touch event between two BasePart objects.
    @param part BasePart -- The initiating BasePart.
    @param part2 BasePart -- The BasePart that should be touched.
    @param toggle boolean | BooleanNumber -- true/0 for touch start, false/1 for touch end.
]]
declare function firetouchinterest(part: BasePart, part2: BasePart, toggle: boolean | BooleanNumber): ()

--[[
    Retrieves the assigned callback property on an Instance (e.g. OnInvoke).
    Normally these properties are write-only; this bypasses that limitation.
    @param object Instance -- The Instance that owns the callback property.
    @param property string -- The name of the callback property to retrieve.
    @return AnyFunction -- The callback function, or nil if unset.
]]
declare function getcallbackvalue(object: Instance, property: string): AnyFunction

--[[
    Returns a hidden Instance container used for safely storing UI elements to avoid detections.
    @return Instance -- The hidden UI container (BasePlayerGui or Folder).
]]
declare function gethui(): Instance

--[[
    Retrieves every Instance from the registry, including nil-parented instances.
    @return { Instance } -- All tracked instances.
]]
declare function getinstances(): { Instance }

--[[
    Returns a list of Instance objects that are currently unparented (exist in memory but outside the DataModel).
    @return { Instance } -- Unparented instances.
]]
declare function getnilinstances(): { Instance }

--[[
    Returns whether the given property of an Instance is scriptable.
    @param object Instance -- The Instance that owns the property.
    @param property string -- The name of the property to check.
    @return boolean -- Whether the property is scriptable.
]]
declare function isscriptable(object: Instance, property: string): boolean

--[[
    Sets the Roblox clipboard to the given data string.
    @param data string -- The data to set as clipboard content.
    @return boolean -- Whether the operation succeeded.
]]
declare function setrbxclipboard(data: string): boolean
--#endregion

--#region Actors
--[[
    Runs a string of source code on a specific Actor's parallel Luau state.
    @param actor Actor -- The Actor to run code on.
    @param source string -- The source code to execute.
    @param ...any -- Arguments to pass to the executed code.
]]
declare function run_on_actor(actor: Actor, source: string, ...: any): ()

--[[
    Creates a communication channel between the main Luau state and Actor states.
    @return (number, BindableEvent) -- The channel ID and associated BindableEvent.
]]
declare function create_comm_channel(): (number, BindableEvent)

--[[
    Returns all Actor instances in the game.
    @return { Actor } -- All Actor instances.
]]
declare function getactors(): { Actor }

--[[
    Retrieves the BindableEvent for a communication channel.
    @param channel any -- The channel ID.
    @return BindableEvent -- The communication channel's event.
]]
declare function get_comm_channel(channel: any): BindableEvent

--[[
    Checks whether the current execution context is running in parallel (on an Actor).
    @return boolean -- Whether running in parallel.
]]
declare function isparallel(): boolean
--#endregion

--#region Metatable
--[[
    Returns the raw metatable of an object, bypassing the __metatable protection field.
    @param object any -- The object whose metatable to retrieve.
    @return AnyTable? -- The raw metatable, or nil if none exists.
]]
declare function getrawmetatable(object: any): AnyTable?

--[[
    Checks whether a table is currently set as readonly.
    @param table AnyTable -- The table to check.
    @return boolean -- Whether the table is readonly.
]]
declare function isreadonly(table: AnyTable): boolean

--[[
    Forcibly sets the metatable of a value, bypassing __metatable protection.
    @param object T -- The value whose metatable will be overwritten.
    @param metatable AnyTable -- The new metatable to assign.
    @return T -- The original object.
]]
declare function setrawmetatable<T>(object: T, metatable: AnyTable): T

--[[
    Sets whether a table is readonly or writable.
    @param table AnyTable -- The table to modify.
    @param state boolean -- true to lock, false to unlock.
]]
declare function setreadonly(table: AnyTable, state: boolean): ()
--#endregion

--#region Miscellaneous
--[[
    Options for an HTTP request.
]]
type Request = {
    -- The target URL.
    Url: string,
    -- HTTP method (GET, POST, PUT, DELETE, etc.).
    Method: string,
    -- Optional request payload.
    Body: string?,
    -- Optional HTTP headers.
    Headers: { [string]: any }?,
    -- Optional cookies.
    Cookies: { [string]: any }?,
}

--[[
    Response from an HTTP request.
]]
type Response = {
    -- The response body.
    Body: string,
    -- HTTP status code.
    StatusCode: number,
    -- Status description.
    StatusMessage: string,
    -- Whether the request was successful.
    Success: boolean,
    -- Response headers.
    Headers: { [string]: any },
}

--[[
    Extra methods added to the game DataModel by executors.
]]
type ExtraDataModel = {
    -- Synchronous HTTP GET request.
    HttpGet: (self: typeof(game), url: string, synchronous: boolean?, httpRequestType: typeof(Enum.HttpRequestType)?, doNotAllowDiabolicalMode: boolean?) -> string,
}

--[[
    Returns the name and version of the currently running executor.
    @return (string, string) -- The executor name and version.
]]
declare function identifyexecutor(): (string, string)

--[[
    Sends an HTTP request to the given URL with the provided options.
    Yields until the request is complete and returns a structured response.
    @param options Request -- The request configuration.
    @return Response -- The response object.
]]
declare function request(options: Request): Response

--[[
    Copies text to the system clipboard.
    @param text string -- The text to copy.
]]
declare function setclipboard(text: string): ()

--[[
    Sets the maximum FPS cap for the Roblox client.
    @param fps number -- The FPS cap to set.
]]
declare function setfpscap(fps: number): ()

--[[
    Sets a Roblox FFlag value by name.
    @param fflagName string -- The name of the FFlag.
    @param value any -- The value to set.
]]
declare function setfflag(fflagName: string, value: any): ()

--[[
    Gets the value of a Roblox FFlag by name.
    @param fflagName string -- The name of the FFlag.
    @return string -- The FFlag value.
]]
declare function getfflag(fflagName: string): (string)

declare game: DataModel & ExtraDataModel
--#endregion

--#region Reflection
--[[
    Checks whether a BasePart is owned by the network (not owned by the client).
    @param part BasePart -- The part to check.
    @return boolean -- Whether the part is network-owned.
]]
declare function isnetworkowner(part: BasePart): boolean

--[[
    Retrieves the value of a hidden or non-scriptable property from an Instance.
    Also returns whether the accessed property was hidden.
    @param instance Instance -- The Instance containing the property.
    @param property_name string -- The name of the property to access.
    @return (any, boolean) -- The property value and whether it was hidden.
]]
declare function gethiddenproperty(instance: Instance, property_name: string): (any, boolean)

--[[
    Retrieves the thread identity of the running Luau thread.
    @return number -- The current thread identity.
]]
declare function getthreadidentity(): number

--[[
    Alias for getthreadidentity.
    @return number -- The current thread identity.
]]
declare function getidentity(): number

--[[
    Assigns a value to a hidden or non-scriptable property of an Instance.
    Returns true if the property was hidden and successfully written.
    @param instance Instance -- The Instance that owns the property.
    @param property_name string -- The name of the property to update.
    @param property_value any -- The new value to assign.
    @return boolean -- Whether the property was hidden and successfully written.
]]
declare function sethiddenproperty(instance: Instance, property_name: string, property_value: any): boolean

--[[
    Toggles the scriptability of a property on an Instance.
    @param object Instance -- The Instance that owns the property.
    @param property string -- The name of the property.
    @param state boolean -- true to enable scriptability, false to disable.
    @return boolean? -- Whether the operation succeeded, or nil if property doesn't exist.
]]
declare function setscriptable(object: Instance, property: string, state: boolean): boolean?

--[[
    Sets the thread identity of the current Luau thread.
    @param id number -- The identity level to set.
]]
declare function setthreadidentity(id: number): ()

--[[
    Alias for setidentity.
    @return number -- The current thread identity.
]]
declare function setidentity(): number
--#endregion

--#region Scripts
--[[
    Returns the Script, LocalScript, or ModuleScript that triggered the current code execution.
    Returns nil if called from an executor thread.
    @return GenericScript? -- The calling script, or nil.
]]
declare function getcallingscript(): GenericScript?

--[[
    Returns a list of all ModuleScript instances that have been loaded (require'd).
    Excludes modules that errored or haven't been required yet.
    @param excludeCore boolean? -- Whether to exclude CoreScripts (default: true).
    @return { ModuleScript } -- Loaded module scripts.
]]
declare function getloadedmodules(excludeCore: boolean?): { ModuleScript }

--[[
    Returns a list of all running scripts in the caller's global state.
    Includes Script, LocalScript, and ModuleScript instances.
    @return { GenericScript } -- Running scripts.
]]
declare function getrunningscripts(): { GenericScript }

--[[
    Retrieves the bytecode of a Script, LocalScript, or ModuleScript.
    Returns nil if the script has no bytecode.
    @param script GenericScript -- The script to retrieve bytecode from.
    @return string? -- The bytecode, or nil.
]]
declare function getscriptbytecode(script: GenericScript): string?

--[[
    Creates and returns a function closure from the compiled bytecode of a script.
    Returns nil if the script has no bytecode.
    @param script GenericScript -- The script to convert into a function.
    @return AnyFunction? -- The script closure, or nil.
]]
declare function getscriptclosure(script: GenericScript): AnyFunction?

--[[
    Returns a SHA-384 hash in hexadecimal format of the raw bytecode for a script.
    Returns nil if the script has no bytecode.
    @param script GenericScript -- The script to hash.
    @return string? -- The hash, or nil.
]]
declare function getscripthash(script: GenericScript): string?

--[[
    Returns a list of all Script, LocalScript, and ModuleScript instances present.
    Excludes CoreScripts by default.
    @return { GenericScript } -- All script instances.
]]
declare function getscripts(): { GenericScript }

--[[
    Returns the global environment table of a given script.
    Throws an error if the script isn't currently running.
    @param script GenericScript -- The script whose environment to retrieve.
    @return { [any]: any } -- The script's environment table.
]]
declare function getsenv(script: GenericScript): { [any]: any }

--[[
    Compiles a string of Luau code and returns it as a runnable function.
    Returns nil and an error message string if the code has errors.
    @param src string -- The source code string to compile.
    @param chunkname string? -- Optional custom chunk name.
    @return (((A...) -> any) | nil, string?) -- The compiled function or nil, and optional error.
]]
declare function loadstring<A...>(src: string, chunkname: string?): (((A...) -> any) | nil, string?)

--[[
    Returns the Script, LocalScript, or ModuleScript associated with a given Luau thread.
    Returns nil for executor-created threads or if the script reference is gone.
    @param Thread thread -- The Luau thread to look up.
    @return GenericScript? -- The associated script, or nil.
]]
declare function getscriptfromthread(Thread: thread): GenericScript?
--#endregion

--#region Signals
--[[
    A Connection object represents an active link to a signal's callback.
    @field Enabled boolean -- Whether the connection is active.
    @field ForeignState boolean -- True if from a foreign Luau state (e.g. CoreScript).
    @field LuaConnection boolean -- True if created from Luau, not C.
    @field Function AnyFunction? -- The bound function, or nil if foreign.
    @field Thread thread? -- The thread that created the connection, or nil if foreign.
]]
declare extern type Connection with
    Enabled: boolean
    ForeignState: boolean
    LuaConnection: boolean
    Function: AnyFunction?
    Thread: thread?
    --[[
        Fires the connected function with the given arguments.
    ]]
    function Fire(self, ...: any): ()
    --[[
        Defers execution of the connected function using task.defer.
    ]]
    function Defer(self, ...: any): ()
    --[[
        Disconnects the connection from the signal.
    ]]
    function Disconnect(self): ()
    --[[
        Prevents the connection from receiving events.
    ]]
    function Disable(self): ()
    --[[
        Re-enables a previously disabled connection.
    ]]
    function Enable(self): ()
end

--[[
    Invokes all Luau connections connected to a given RBXScriptSignal immediately.
    @param signal RBXScriptSignal<T...> -- The signal whose connections to fire.
    @param ... T... -- Arguments to pass to the connected functions.
]]
declare function firesignal<T...>(signal: RBXScriptSignal<T...>, ...: T...): ()

--[[
    Retrieves all Connection objects currently attached to a given RBXScriptSignal.
    @param signal RBXScriptSignal<T...> -- The signal to inspect.
    @return { Connection } -- Array of Connection objects.
]]
declare function getconnections<T...>(signal: RBXScriptSignal<T...>): { Connection }

--[[
    Compresses a string with the LZ4 compression algorithm.
    @param data string -- The string to compress.
    @return string -- The compressed string.
]]
declare function lz4compress(data: string): string

--[[
    Decompresses an LZ4-compressed string back to regular data.
    @param data string -- The compressed data.
    @param size number -- The expected decompressed size.
    @return string -- The decompressed string.
]]
declare function lz4decompress(data: string, size: number): string

--[[
    Displays a Windows message box dialog.
    @param text string -- The message text.
    @param caption string -- The dialog caption/title.
    @param flags number -- Message box type flags.
    @return number -- The button pressed by the user.
]]
declare function messagebox(text: string, caption: string, flags: number): number

--[[
    Queues code to be executed on the server after a teleport.
    @param code string -- The code to execute after teleport.
]]
declare function queue_on_teleport(code: string): ()

--[[
    Replicates a signal to the server with the provided arguments.
    @param signal RBXScriptSignal<T...> -- The signal to replicate.
    @param ... T... -- Arguments to pass to the signal.
]]
declare function replicatesignal<T...>(signal: RBXScriptSignal<T...>, ...: T...): ()

--[[
    Checks whether a given signal can be replicated.
    @param signal RBXScriptSignal -- The signal to check.
    @return boolean -- Whether the signal can be replicated.
]]
declare function cansignalreplicate(signal: RBXScriptSignal): boolean
--#endregion

--#region WebSocket
--[[
    Represents an active WebSocket connection.
]]
type WebSocketConnection = {
    -- Signal fired when a message is received over the WebSocket connection.
    OnMessage: RBXScriptSignal<string>,
    -- Signal fired when the WebSocket connection closes.
    OnClose: RBXScriptSignal<()>,
    --[[
        Sends a message over the WebSocket connection.
        @param self WebSocketConnection -- The connection.
        @param message string -- The message to send.
    ]]
    Send: (self: WebSocketConnection, message: string) -> (),
    --[[
        Closes the WebSocket connection.
        @param self WebSocketConnection -- The connection.
    ]]
    Close: (self: WebSocketConnection) -> (),
}

--[[
    Provides a lightweight interface for establishing and working with WebSocket connections.
]]
type WebSocket = {
    -- Attempts to create a new connection to the provided WebSocket URL.
    connect: (url: string) -> WebSocketConnection
}
declare WebSocket: WebSocket
--#endregion