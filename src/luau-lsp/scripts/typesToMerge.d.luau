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

--#region Bit
--[[
    Bitwise operations library.
]]
type bit = {
    -- Adds numbers using bitwise arithmetic.
    badd: (...number) -> number,
    -- Subtracts numbers using bitwise arithmetic.
    bsub: (...number) -> number,
    -- Multiplies numbers using bitwise arithmetic.
    bmul: (...number) -> number,
    -- Divides numbers using bitwise arithmetic.
    bdiv: (...number) -> number,
    -- Bitwise AND of all arguments.
    band: (...number) -> number,
    -- Bitwise OR of all arguments.
    bor: (...number) -> number,
    -- Bitwise XOR of all arguments.
    bxor: (...number) -> number,
    -- Bitwise NOT of the given value.
    bnot: (value: number) -> number,
    -- Swaps the byte order of the given value.
    bswap: (value: number) -> number,
    -- Rotates bits to the right.
    ror: (value: number, count: number) -> number,
    -- Rotates bits to the left.
    rol: (value: number, count: number) -> number,
    -- Logical left shift.
    lshift: (value: number, count: number) -> number,
    -- Logical right shift.
    rshift: (value: number, count: number) -> number,
    -- Arithmetic right shift.
    arshift: (value: number, count: number) -> number,
    -- Converts a number to a hexadecimal string.
    tohex: (value: number) -> string,
    -- Normalizes a number to a 32-bit integer.
    tobit: (value: number) -> number,
}
declare bit: bit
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

--#region Filter
--[[
    Base class for hook filters used with hookfunction, hookmetamethod, and getfilter.
    See: https://actualmasteroogway.github.io/synapse-x-documentation/reference/class/FilterBase.html
]]
declare extern type FilterBase with
end

--[[
    Alias for FilterBase.
]]
type Filter = FilterBase

--[[
    Inverts another filter. Matches when the target filter does not match.
]]
declare extern type NotFilter extends FilterBase with
    -- The filter to invert.
    Target: FilterBase
end
declare NotFilter: {
    --[[
        Creates a filter that matches when `target` does not match.
        @param target FilterBase -- The filter to invert.
        @return NotFilter -- The inverted filter.
    ]]
    new: (target: FilterBase) -> NotFilter,
}

--[[
    Matches when any of the contained filters match.
]]
declare extern type AnyFilter extends FilterBase with
    -- A list of filters.
    Filters: { FilterBase }
end
declare AnyFilter: {
    --[[
        Creates a filter that matches if any of the given filters match.
        @param filters { FilterBase }? -- Filters to combine with OR.
        @return AnyFilter -- The combined filter.
    ]]
    new: (filters: { FilterBase }?) -> AnyFilter,
}

--[[
    Matches when all of the contained filters match.
]]
declare extern type AllFilter extends FilterBase with
    -- A list of filters.
    Filters: { FilterBase }
end
declare AllFilter: {
    --[[
        Creates a filter that matches only if every given filter matches.
        @param filters { FilterBase }? -- Filters to combine with AND.
        @return AllFilter -- The combined filter.
    ]]
    new: (filters: { FilterBase }?) -> AllFilter,
}

--[[
    Matches when the argument at `index` has the given Luau type.
]]
declare extern type TypeFilter extends FilterBase with
    -- 1-based argument index to check.
    ArgumentIndex: number
    -- Expected type name (e.g. "string", "number", "table").
    ArgumentType: string
end
declare TypeFilter: {
    --[[
        Creates a filter that matches an argument's Luau type.
        @param index number -- 1-based argument index.
        @param typeName string -- Expected type name.
        @return TypeFilter -- The type filter.
    ]]
    new: (index: number, typeName: string) -> TypeFilter,
}

--[[
    Matches when the current namecall method equals the given method name.
]]
declare extern type NamecallFilter extends FilterBase with
    -- The namecall method to match (e.g. "FireServer").
    NamecallMethod: string
end
declare NamecallFilter: {
    --[[
        Creates a filter that matches a __namecall method.
        @param method string -- The method name to match.
        @return NamecallFilter -- The namecall filter.
    ]]
    new: (method: string) -> NamecallFilter,
}

--[[
    Matches when the argument at `argument_index` is an Instance of the given class.
]]
declare extern type InstanceTypeFilter extends FilterBase with
    -- 1-based argument index to check.
    ArgumentIndex: number
    -- Expected Instance class name.
    InstanceType: string
end
declare InstanceTypeFilter: {
    --[[
        Creates a filter that matches an Instance argument's class.
        @param argument_index number -- 1-based argument index.
        @param instance_type string -- Expected Instance class name.
        @return InstanceTypeFilter -- The instance type filter.
    ]]
    new: (argument_index: number, instance_type: string) -> InstanceTypeFilter,
}

--[[
    Matches when the argument at `argument_index` is a userdata of the given type.
]]
declare extern type UserdataTypeFilter extends FilterBase with
    -- 1-based argument index to check.
    ArgumentIndex: number
    -- Expected userdata type (write-only).
    UserdataType: any
end
declare UserdataTypeFilter: {
    --[[
        Creates a filter that matches a userdata argument's type.
        @param argument_index number -- 1-based argument index.
        @param userdata_type any -- Expected userdata type.
        @return UserdataTypeFilter -- The userdata type filter.
    ]]
    new: (argument_index: number, userdata_type: any) -> UserdataTypeFilter,
}

--[[
    Matches when the argument at `argument_index` equals the given value.
]]
declare extern type ArgumentFilter extends FilterBase with
    -- 1-based argument index to check.
    ArgumentIndex: number
    -- Expected argument value.
    Argument: any
    -- Whether nil arguments should be stripped before comparing.
    StripNull: boolean
end
declare ArgumentFilter: {
    --[[
        Creates a filter that matches a specific argument value.
        @param argument_index number -- 1-based argument index.
        @param argument any -- Expected argument value.
        @return ArgumentFilter -- The argument filter.
    ]]
    new: (argument_index: number, argument: any) -> ArgumentFilter,
}

--[[
    Matches when the call has the given number of arguments.
]]
declare extern type ArgCountFilter extends FilterBase with
    -- Expected argument count.
    ArgumentCount: number
end
declare ArgCountFilter: {
    --[[
        Creates a filter that matches a specific argument count.
        @param argument_count number -- Expected number of arguments.
        @return ArgCountFilter -- The argument count filter.
    ]]
    new: (argument_count: number) -> ArgCountFilter,
}

--[[
    Matches based on whether the caller is an executor thread.
]]
declare extern type CallerFilter extends FilterBase with
    -- If true, matches when the caller is not an executor thread.
    Invert: boolean
end
declare CallerFilter: {
    --[[
        Creates a filter that matches based on the calling thread.
        @param invert boolean -- If true, inverts the caller check.
        @return CallerFilter -- The caller filter.
    ]]
    new: (invert: boolean) -> CallerFilter,
}

--[[
    Wraps a function so it only runs the filter_function when the filter matches;
    otherwise the original_function is called.
    @param filter FilterBase -- The filter to evaluate.
    @param original_function AnyFunction -- Function to call when the filter does not match.
    @param filter_function AnyFunction -- Function to call when the filter matches.
    @return AnyFunction -- The filtered wrapper function.
]]
declare function getfilter<A..., R...>(filter: FilterBase, original_function: GenericFunction<A..., R...>, filter_function: GenericFunction<A..., R...>): GenericFunction<A..., R...>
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
    @param filter FilterBase? -- Optional filter; the hook only runs when the filter matches.
    @return GenericFunction<A..., R...> -- The original unhooked function.
]]
declare function hookfunction<A..., R...>(function_to_hook: GenericFunction<A..., R...>, hook: GenericFunction<A..., R...>, filter: FilterBase?): GenericFunction<A..., R...>

--[[
    Alias for hookfunction.
]]
declare function hookclosure<A..., R...>(function_to_hook: GenericFunction<A..., R...>, hook: GenericFunction<A..., R...>, filter: FilterBase?): GenericFunction<A..., R...>

--[[
    Alias for hookfunction.
]]
declare function hookfunc<A..., R...>(function_to_hook: GenericFunction<A..., R...>, hook: GenericFunction<A..., R...>, filter: FilterBase?): GenericFunction<A..., R...>

--[[
    Alias for hookfunction.
]]
declare function hook_func<A..., R...>(function_to_hook: GenericFunction<A..., R...>, hook: GenericFunction<A..., R...>, filter: FilterBase?): GenericFunction<A..., R...>

--[[
    Alias for hookfunction.
]]
declare function hook_function<A..., R...>(function_to_hook: GenericFunction<A..., R...>, hook: GenericFunction<A..., R...>, filter: FilterBase?): GenericFunction<A..., R...>

--[[
    Hooks a metamethod on an object. Internally uses hookfunction to hook specific metamethods.
    Takes any Luau object that can have a metatable, and attempts to hook the specified metamethod.

    @param object AnyTable | Instance -- The object which has a metatable.
    @param metamethod_name string -- The name of the metamethod to hook.
    @param hook GenericFunction<A..., R...> -- The function that will be used as a hook.
    @param arg_guard boolean? -- If true, validates argument count before running the hook (default: true).
    @param filter FilterBase? -- Optional filter; the hook only runs when the filter matches.
    @return GenericFunction<A..., R...> -- The original unhooked metamethod.
]]
declare function hookmetamethod<A..., R...>(object: AnyTable | Instance, metamethod_name: string, hook: GenericFunction<A..., R...>, arg_guard: boolean?, filter: FilterBase?): GenericFunction<A..., R...>

--[[
    Alias for hookmetamethod.
]]
declare function hook_metamethod<A..., R...>(object: AnyTable | Instance, metamethod_name: string, hook: GenericFunction<A..., R...>, arg_guard: boolean?, filter: FilterBase?): GenericFunction<A..., R...>

--[[
    Checks whether a metamethod on an object is currently hooked.

    @param object AnyTable | Instance -- The object which has a metatable.
    @param metamethod_name string -- The name of the metamethod to check.
    @return boolean -- Whether the metamethod is hooked.
]]
declare function ismetamethodhooked(object: AnyTable | Instance, metamethod_name: string): boolean

--[[
    Checks whether a given function is currently hooked.

    @param func AnyFunction -- The function to check.
    @return boolean -- Whether the function is hooked.
]]
declare function is_function_hooked(func: AnyFunction): boolean

--[[
    Alias for is_function_hooked.
]]
declare function isfunctionhooked(func: AnyFunction): boolean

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
    Alias for isexecutorclosure.

    @param func AnyFunction -- The function to check.
    @return boolean -- Whether the function is an executor closure.
]]
declare function isourclosure(func: AnyFunction): boolean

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
    @param name string? -- Optional name for the wrapped C closure.
    @return GenericFunction<A..., R...> -- The wrapped C closure.
]]
declare function newcclosure<A..., R...>(function_to_wrap: GenericFunction<A..., R...>, name: string?): GenericFunction<A..., R...>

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
    Alias for restorefunction.
]]
declare function unhookfunction(functionToRestore: AnyFunction): ()

--[[
    Alias for restorefunction.
]]
declare function unhook_function(functionToRestore: AnyFunction): ()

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
        Wraps a function for use with the oth hooking library.
        @param func AnyFunction -- The function to wrap.
        @return AnyFunction -- The wrapped function.
    ]]
    wrap: (func: AnyFunction) -> AnyFunction,
    --[[
        Un-hooks a function hooked with oth.hook. The second parameter is not required if the function has only been hooked once.
        @param functionToRestore AnyFunction -- The function to un-hook.
        @return boolean -- Whether the un-hook succeeded.
    ]]
    unhook: (functionToRestore: AnyFunction) -> (),
    -- Alias for unhook.
    un_hook: (functionToRestore: AnyFunction) -> (),
    --[[
        Returns the original thread this hook comes from, or nil if the current thread is not a hook.
        @return thread? -- The original thread.
    ]]
    get_original_thread: () -> thread?,
    -- Alias for get_original_thread.
    getoriginalthread: () -> thread?,
    --[[
        Returns true if the current thread is a hook thread.
        @return boolean -- Whether this is a hook thread.
    ]]
    is_hook_thread: () -> boolean,
    -- Alias for is_hook_thread.
    ishookthread: () -> boolean,
    --[[
        Returns whether a function is currently hooked with oth.
        @param func AnyFunction -- The function to check.
        @return boolean -- Whether the function is hooked.
    ]]
    is_hooked: (func: AnyFunction) -> boolean,
    -- Alias for is_hooked.
    ishooked: (func: AnyFunction) -> boolean,
    --[[
        Returns a function that can be used to call the original function in the context of a hook thread.
        Useful when a function is hooked multiple times and the callback from oth.hook executes the next
        hook in the chain instead of the original function.
        @param cfunctionToGetRootCallback GenericFunction<A..., R...> -- The hooked function.
        @return GenericFunction<A..., R...> -- The root callback.
    ]]
    get_root_callback: <A..., R...>(cfunctionToGetRootCallback: GenericFunction<A..., R...>) -> GenericFunction<A..., R...>,
    -- Alias for get_root_callback.
    getrootcallback: <A..., R...>(cfunctionToGetRootCallback: GenericFunction<A..., R...>) -> GenericFunction<A..., R...>,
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

--[[
    Shows the console window.
]]
declare function rconsoleshow(): ()

--[[
    Hides the console window.
]]
declare function rconsolehide(): ()

--[[
    Toggles the console window visibility.
]]
declare function rconsoletoggle(): ()

--[[
    Returns whether the console window is currently hidden.
    @return boolean -- Whether the console is hidden.
]]
declare function rconsolehidden(): boolean

--[[
    Brings the console window to the top.
]]
declare function rconsoletop(): ()

--[[
    Alias for rconsolesettitle.
    @param title string -- The title to set.
]]
declare function rconsolename(title: string): ()

--[[
    Prints an error message to the console.
    @param message any -- The message to print.
]]
declare function rconsoleerr(message: any): ()

--[[
    Prints an info message to the console.
    @param message any -- The message to print.
]]
declare function rconsoleinfo(message: any): ()

--[[
    Prints a warning message to the console.
    @param message any -- The message to print.
]]
declare function rconsolewarn(message: any): ()
--#endregion

--#region Cryptography
--[[
    Cipher modes supported by crypt.encrypt and crypt.decrypt.
]]
type CryptCipherMode = "CBC" | "ECB" | "CTR" | "CFB" | "OFB" | "GCM"

--[[
    Hash algorithms supported by crypt.hash.
]]
type CryptHashAlgorithm = "shA" | "sha384" | "sha512" | "md5" | "sha256" | "sha3-224" | "sha3-256" | "sha3-512"
type cryptUser = {
    encrypt: (data: string, key: string, iv: string?, mode: CryptCipherMode?) -> (string, string),
    decrypt: (data: string, key: string, iv: string, mode: CryptCipherMode) -> string,
}
type crypt = {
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

    -- Encrypts data with a user-derived key.
    userencrypt: (data: string, key: string, iv: string?, mode: CryptCipherMode?) -> (string, string),
    -- Alias for userencrypt.
    user_encrypt: (data: string, key: string, iv: string?, mode: CryptCipherMode?) -> (string, string),
    -- Decrypts data with a user-derived key.
    userdecrypt: (data: string, key: string, iv: string, mode: CryptCipherMode) -> string,
    -- Alias for userdecrypt.
    user_decrypt: (data: string, key: string, iv: string, mode: CryptCipherMode) -> string,
    user: cryptUser,

    -- Seals data with a public key.
    sealencrypt: (data: string, key: string) -> string,
    -- Alias for sealencrypt.
    seal_encrypt: (data: string, key: string) -> string,
    -- Opens sealed data with a private key.
    sealdecrypt: (data: string, key: string) -> string,
    -- Alias for sealdecrypt.
    seal_decrypt: (data: string, key: string) -> string,
    -- Alias for sealencrypt.
    seal: (data: string, key: string) -> string,
    -- Generates a public/private key pair for sealing.
    sealkeygen: () -> (string, string),
    -- Alias for sealkeygen.
    seal_keygen: () -> (string, string),

    -- Signs data with a private key.
    sign: (data: string, key: string) -> string,
    -- Verifies a signed message with a public key.
    signopen: (data: string, key: string) -> string,
    -- Alias for signopen.
    sign_open: (data: string, key: string) -> string,
    -- Generates a public/private key pair for signing.
    signkeygen: () -> (string, string),
    -- Alias for signkeygen.
    sign_keygen: () -> (string, string),
    -- Alias for signkeygen.
    signcreate: () -> (string, string),
    -- Alias for signkeygen.
    sign_create: () -> (string, string),

    -- Compresses data with LZ4.
    lz4: (data: string) -> string,
    -- Compresses data with LZ4.
    lz4compress: (data: string) -> string,
    -- Alias for lz4compress.
    lz4_compress: (data: string) -> string,
    -- Decompresses LZ4-compressed data.
    lz4decompress: (data: string) -> string,
    -- Alias for lz4decompress.
    lz4_decompress: (data: string) -> string,

    -- Encodes data as hexadecimal.
    hex: (data: string) -> string,
    -- Encodes data as hexadecimal.
    hexencode: (data: string) -> string,
    -- Alias for hexencode.
    hex_encode: (data: string) -> string,
    -- Decodes hexadecimal data.
    hexdecode: (data: string) -> string,
    -- Alias for hexdecode.
    hex_decode: (data: string) -> string,

    -- Encodes a string with Base64 encoding.
    base64: (data: string) -> string,
    --[[
        Encodes a string with Base64 encoding.
        Alias for the global base64encode function.
        @param data string -- The string to encode.
        @return string -- The Base64-encoded string.
    ]]
    base64encode: (data: string) -> string,
    -- Alias for base64encode.
    base64_encode: (data: string) -> string,
    --[[
        Decodes a Base64-encoded string back into its original form.
        Alias for the global base64decode function.
        @param data string -- The Base64-encoded string to decode.
        @return string -- The decoded string.
    ]]
    base64decode: (data: string) -> string,
    -- Alias for base64decode.
    base64_decode: (data: string) -> string,

    --[[
        Generates a secure random key for encryption.
        @return string -- The generated key.
    ]]
    generatekey: () -> string,
    -- Alias for generatekey.
    generate_key: () -> string,
    --[[
        Generates a secure random byte string of the specified size.
        @param size number -- The number of bytes to generate.
        @return string -- The random bytes.
    ]]
    generatebytes: (size: number) -> string,
    -- Alias for generatebytes.
    generate_bytes: (size: number) -> string,
    -- Generates a secure random byte string of the specified size.
    random: (size: number) -> string,

    -- Derives a key from a password using PBKDF.
    derivekey: (password: string, salt: string, iterations: number, keyLength: number) -> string,
    -- Alias for derivekey.
    derive_key: (password: string, salt: string, iterations: number, keyLength: number) -> string,
    -- Derives a password hash from a password and salt.
    derivepassword: (password: string, salt: string) -> string,
    -- Alias for derivepassword.
    derive_password: (password: string, salt: string) -> string,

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
    -- Function source definition.
    source: string,
    -- Truncated source path.
    short_src: string,
    -- Line where the function was defined.
    linedefined: number,
    -- The function itself.
    func: AnyFunction,
    -- Whether the function is Lua, C, or the main chunk.
    what: "Lua" | "C" | "main",
    -- Current line of execution.
    currentline: number,
    -- Function name.
    name: string,
    -- Name scope (e.g. global, local, method).
    namewhat: string,
    -- Number of upvalues.
    nups: number,
    -- Number of parameters.
    numparams: number,
    -- Whether the function is variadic.
    is_vararg: BooleanNumber,
}

--[[
    Fields accepted by debug.setinfo to spoof a function's debug identity.
]]
type DebugSetInfo = {
    -- Function name to spoof.
    name: string?,
    -- Source definition to spoof.
    source: string?,
    -- Truncated source path to spoof.
    short_src: string?,
    -- Current line to spoof.
    currentline: number?,
}

--[[
    A single frame returned by debug.getcallstack.
]]
type DebugCallStackEntry = {
    -- Function source definition.
    source: string,
    -- Start line of the frame.
    line: number,
    -- Whether the frame is Lua or C.
    what: "Lua" | "C",
    -- Function name.
    name: string,
    -- The function itself.
    func: AnyFunction,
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

    --[[
        Returns information about a function or stack frame.
        @param func_or_level AnyFunction | number -- The function or stack level.
        @param what string? -- Optional filter: "n" (name), "s" (source), "l" (currentline), "f" (func).
        @return DebugInfo -- The function information.
    ]]
    getinfo: (func_or_level: AnyFunction | number, what: string?) -> DebugInfo,

    --[[
        Sets debug info on a function (name, source, short_src, currentline).
        @param func AnyFunction -- The function whose info to change.
        @param info DebugSetInfo -- The fields to overwrite.
    ]]
    setinfo: (func: AnyFunction, info: DebugSetInfo) -> (),

    --[[
        Returns whether a stack level is valid.
        @param level number -- The stack level to check.
        @return boolean -- Whether the level exists on the stack.
    ]]
    isvalidlevel: (level: number) -> boolean,
    --[[
        Alias for isvalidlevel.
        @param level number -- The stack level to check.
        @return boolean -- Whether the level exists on the stack.
    ]]
    validlevel: (level: number) -> boolean,

    --[[
        Returns the entire call stack's information, optionally starting at an offset.
        @param offset number? -- The frame index to begin at.
        @return { DebugCallStackEntry } -- Stack frames.
    ]]
    getcallstack: (offset: number?) -> { DebugCallStackEntry },

    --[[
        Sets the debug name of a function or stack frame.
        @param target AnyFunction | number -- The function or stack level.
        @param name string -- The name to assign.
    ]]
    setname: (target: AnyFunction | number, name: string) -> (),
    --[[
        Returns the Luau registry table.
        @return AnyTable -- The registry table.
    ]]
    getregistry: () -> AnyTable,
    --[[
        Returns whether an object is in a safe environment.
        @param object (AnyFunction | AnyTable | thread)? -- The object to check.
        @return boolean? -- Whether the object is in a safe environment.
    ]]
    getsafeenv: (object: (AnyFunction | AnyTable | thread)?) -> boolean?,
    --[[
        Sets whether an object is in a safe environment.
        @param object AnyFunction | AnyTable | thread | boolean -- The object to modify.
        @param safe boolean? -- Whether the environment should be safe.
    ]]
    setsafeenv: (object: AnyFunction | AnyTable | thread | boolean, safe: boolean?) -> (),
}
declare debug: debug & typeof(debug)

--[[
    Alias for debug.getconstant.
]]
declare function getconstant(func_or_level: AnyFunction | number, index: number): BuiltIn

--[[
    Alias for debug.getconstants.
]]
declare function getconstants(func_or_level: AnyFunction | number): { BuiltIn }

--[[
    Alias for debug.getproto.
]]
declare getproto:
    ((func_or_level: AnyFunction | number, index: number, activated: true) -> { AnyFunction })
    & ((func_or_level: AnyFunction | number, index: number, activated: false?) -> AnyFunction)

--[[
    Alias for debug.getprotos.
]]
declare function getprotos(func_or_level: AnyFunction | number): { AnyFunction }

--[[
    Alias for debug.getstack.
]]
declare function getstack(level: number, index: number?): any | AnyArray

--[[
    Alias for debug.getupvalue.
]]
declare function getupvalue(func_or_level: AnyFunction | number, index: number): any

--[[
    Alias for debug.getupvalues.
]]
declare function getupvalues(func_or_level: AnyFunction | number): AnyArray?

--[[
    Alias for debug.setconstant.
]]
declare function setconstant(func_or_level: AnyFunction | number, index: number, value: BuiltIn): ()

--[[
    Alias for debug.setstack.
]]
declare function setstack(level: number, index: number, value: any): ()

--[[
    Alias for debug.setupvalue.
]]
declare function setupvalue(func_or_level: AnyFunction | number, index: number, value: any): ()

--[[
    Alias for debug.setname.
]]
declare function setname(target: AnyFunction | number, name: string): ()

--[[
    Alias for debug.getregistry.
]]
declare function getregistry(): AnyTable

--[[
    Alias for debug.getsafeenv.
]]
declare function getsafeenv(object: (AnyFunction | AnyTable | thread)?): boolean?

--[[
    Alias for debug.setsafeenv.
]]
declare function setsafeenv(object: AnyFunction | AnyTable | thread | boolean, safe: boolean?): ()

--[[
    Alias for debug.getinfo.
]]
declare function getinfo(func_or_level: AnyFunction | number, what: string?): DebugInfo

--[[
    Alias for debug.setinfo.
]]
declare function setinfo(func: AnyFunction, info: DebugSetInfo): ()

--[[
    Alias for debug.getcallstack.
]]
declare function getcallstack(offset: number?): { DebugCallStackEntry }

--[[
    Alias for debug.isvalidlevel.
]]
declare function isvalidlevel(level: number): boolean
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
    -- Computed text size (read-only).
    TextBounds: Vector2
    -- Font used to render the text.
    Font: DrawFont | number
    -- Size of the text.
    Size: number
    -- Whether to horizontally center the text.
    Center: boolean
    -- Alias for Center.
    Centered: boolean
    -- Whether to draw an outline.
    Outline: boolean
    -- Alias for Outline.
    Outlined: boolean
    -- Outline color.
    OutlineColor: Color3
    -- Outline opacity.
    OutlineOpacity: number
    -- Top-left corner position.
    Position: Vector2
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
    -- Whether the image data has finished loading.
    Loaded: boolean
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

--#region CustomConnection
--[[
    A connection returned by CustomConnection:Connect / :Once.
]]
type CustomConnectionSignal = {
    -- Whether the connection is still active.
    Connected: boolean,
    --[[
        Disconnects this connection from the signal.
        @param self CustomConnectionSignal -- The connection to disconnect.
    ]]
    Disconnect: (self: CustomConnectionSignal) -> (),
}

--[[
    A custom signal used by DrawingImmediate.GetPaint and actor state events.
]]
type CustomConnection = {
    --[[
        Connects a callback that runs every time the signal fires.
        @param self CustomConnection -- The signal.
        @param f (...any) -> () -- The callback.
        @return CustomConnectionSignal -- The connection.
    ]]
    Connect: (self: CustomConnection, f: (...any) -> ()) -> CustomConnectionSignal,
    --[[
        Connects a callback that runs once, then disconnects.
        @param self CustomConnection -- The signal.
        @param f (...any) -> () -- The callback.
        @return CustomConnectionSignal -- The connection.
    ]]
    Once: (self: CustomConnection, f: (...any) -> ()) -> CustomConnectionSignal,
    --[[
        Yields until the signal fires, then returns the fired arguments.
        @param self CustomConnection -- The signal.
        @return ...any -- The fired arguments.
    ]]
    Wait: (self: CustomConnection) -> ...any,
    --[[
        Fires the signal with the given arguments.
        @param self CustomConnection -- The signal.
        @param ...any -- Arguments to fire with.
    ]]
    Fire: (self: CustomConnection, ...any) -> (),
}
type CustomConnectionLibrary = {
    -- Creates a new CustomConnection.
    new: () -> CustomConnection,
}

--[[
    Alias for CustomConnectionSignal.
]]
type PsmConnection = CustomConnectionSignal
--[[
    Alias for CustomConnection.
]]
type VoltSignal = CustomConnection
--[[
    Alias for CustomConnection.
]]
type PsmSignal = CustomConnection
--[[
    Alias for CustomConnectionLibrary.
]]
type VoltSignalLibrary = CustomConnectionLibrary
--[[
    Alias for CustomConnectionLibrary.
]]
type PsmSignalLibrary = CustomConnectionLibrary

--[[
    Volt's Custom Signal Library.
]]
declare VoltSignal: CustomConnectionLibrary
--[[
    Standard Signal Library.
]]
declare Signal: CustomConnectionLibrary
--[[
    Potassium's Custom Signal Library.
]]
declare PsmSignal: CustomConnectionLibrary

--[[
    Synapse Z's Custom Signal Library.
]]
declare SynSignal: CustomConnectionLibrary
--#endregion

--#region DrawFont / DrawingImmediate
--[[
    Options for registering a custom DrawFont.
]]
type DrawFontOptions = {
    -- Pixel size of the font atlas.
    PixelSize: number,
    -- Optional glyph ranges to include.
    Glyphs: { { number } }?,
}

--[[
    A custom font usable with Drawing text objects and DrawingImmediate.
]]
type DrawFont = {
    --[[
        Measures the rendered size of text at the given font size.
        @param self DrawFont -- The font.
        @param size number -- The font size.
        @param text string -- The text to measure.
        @return Vector2 -- The text bounds.
    ]]
    GetTextBounds: (self: DrawFont, size: number, text: string) -> Vector2,
}

--[[
    Library for registering custom drawing fonts.
]]
type DrawFontLibrary = {
    --[[
        Registers font data and returns a DrawFont that can be used with Drawing APIs.
        @param data string -- Raw font file bytes.
        @param options DrawFontOptions -- Registration options.
        @return DrawFont? -- The registered font, or nil on failure.
    ]]
    Register: (data: string, options: DrawFontOptions) -> DrawFont?,
}
declare DrawFont: DrawFontLibrary

--[[
    Immediate-mode drawing API. Primitives only persist for the current paint callback.
    DrawingImmediate.* APIs can only be called from a GetPaint event.
]]
type DrawingImmediate = {
    -- Font identifiers available for immediate-mode text.
    Fonts: DrawingFonts,
    --[[
        Returns a signal that fires every render step for a specific zIndex.
        Lower zIndex events fire before higher ones. DrawingImmediate APIs can only be called inside these callbacks.
        @param zIndex number? -- The z-index the event will fire on.
        @return CustomConnection -- The paint signal.
    ]]
    GetPaint: (zIndex: number?) -> CustomConnection,
    --[[
        Renders a line between two points.
        @param p1 Vector2 -- Start point.
        @param p2 Vector2 -- End point.
        @param color Color3 -- Line color.
        @param opacity number -- Opacity from 0 to 1.
        @param thickness number -- Line thickness.
    ]]
    Line: (p1: Vector2, p2: Vector2, color: Color3, opacity: number, thickness: number) -> (),
    --[[
        Renders a circle outline at the given center.
        @param center Vector2 -- Center of the circle.
        @param radius number -- Circle radius.
        @param color Color3 -- Outline color.
        @param opacity number -- Opacity from 0 to 1.
        @param numSides number -- Number of sides used to approximate the circle.
        @param thickness number -- Outline thickness.
    ]]
    Circle: (center: Vector2, radius: number, color: Color3, opacity: number, numSides: number, thickness: number) -> (),
    --[[
        Renders a filled circle at the given center.
        @param center Vector2 -- Center of the circle.
        @param radius number -- Circle radius.
        @param color Color3 -- Fill color.
        @param opacity number -- Opacity from 0 to 1.
        @param numSides number -- Number of sides used to approximate the circle.
    ]]
    FilledCircle: (center: Vector2, radius: number, color: Color3, opacity: number, numSides: number) -> (),
    --[[
        Renders a triangle outline between three points.
        @param p1 Vector2 -- First point.
        @param p2 Vector2 -- Second point.
        @param p3 Vector2 -- Third point.
        @param color Color3 -- Outline color.
        @param opacity number -- Opacity from 0 to 1.
        @param thickness number -- Outline thickness.
    ]]
    Triangle: (p1: Vector2, p2: Vector2, p3: Vector2, color: Color3, opacity: number, thickness: number) -> (),
    --[[
        Renders a filled triangle between three points.
        @param p1 Vector2 -- First point.
        @param p2 Vector2 -- Second point.
        @param p3 Vector2 -- Third point.
        @param color Color3 -- Fill color.
        @param opacity number -- Opacity from 0 to 1.
    ]]
    FilledTriangle: (p1: Vector2, p2: Vector2, p3: Vector2, color: Color3, opacity: number) -> (),
    --[[
        Renders a rectangle outline at the given top-left corner.
        @param topLeft Vector2 -- Top-left corner.
        @param size Vector2 -- Width and height.
        @param color Color3 -- Outline color.
        @param opacity number -- Opacity from 0 to 1.
        @param rounding number -- Corner rounding.
        @param thickness number -- Outline thickness.
    ]]
    Rectangle: (topLeft: Vector2, size: Vector2, color: Color3, opacity: number, rounding: number, thickness: number) -> (),
    --[[
        Renders a filled rectangle at the given top-left corner.
        @param topLeft Vector2 -- Top-left corner.
        @param size Vector2 -- Width and height.
        @param color Color3 -- Fill color.
        @param opacity number -- Opacity from 0 to 1.
        @param rounding number -- Corner rounding.
    ]]
    FilledRectangle: (topLeft: Vector2, size: Vector2, color: Color3, opacity: number, rounding: number) -> (),
    --[[
        Renders a quad outline between four points.
        @param p1 Vector2 -- First point.
        @param p2 Vector2 -- Second point.
        @param p3 Vector2 -- Third point.
        @param p4 Vector2 -- Fourth point.
        @param color Color3 -- Outline color.
        @param opacity number -- Opacity from 0 to 1.
        @param thickness number -- Outline thickness.
    ]]
    Quad: (p1: Vector2, p2: Vector2, p3: Vector2, p4: Vector2, color: Color3, opacity: number, thickness: number) -> (),
    --[[
        Renders a filled quad between four points.
        @param p1 Vector2 -- First point.
        @param p2 Vector2 -- Second point.
        @param p3 Vector2 -- Third point.
        @param p4 Vector2 -- Fourth point.
        @param color Color3 -- Fill color.
        @param opacity number -- Opacity from 0 to 1.
    ]]
    FilledQuad: (p1: Vector2, p2: Vector2, p3: Vector2, p4: Vector2, color: Color3, opacity: number) -> (),
    --[[
        Renders text at a specified position.
        @param position Vector2 -- Text position.
        @param font DrawFont | number -- Font or Drawing.Fonts id.
        @param fontSize number -- Font size.
        @param color Color3 -- Text color.
        @param opacity number -- Opacity from 0 to 1.
        @param text string -- The text to render.
        @param center boolean -- Whether to center the text on position.
    ]]
    Text: (position: Vector2, font: DrawFont | number, fontSize: number, color: Color3, opacity: number, text: string, center: boolean) -> (),
    --[[
        Renders outlined text at a specified position.
        @param position Vector2 -- Text position.
        @param font DrawFont | number -- Font or Drawing.Fonts id.
        @param fontSize number -- Font size.
        @param color Color3 -- Text color.
        @param opacity number -- Opacity from 0 to 1.
        @param outlineColor Color3 -- Outline color.
        @param outlineOpacity number -- Outline opacity from 0 to 1.
        @param text string -- The text to render.
        @param center boolean -- Whether to center the text on position.
    ]]
    OutlinedText: (position: Vector2, font: DrawFont | number, fontSize: number, color: Color3, opacity: number, outlineColor: Color3, outlineOpacity: number, text: string, center: boolean) -> (),
}
declare DrawingImmediate: DrawingImmediate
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

--#region LuaStateProxy
--[[
    A proxy for a Luau VM state (the main game state or an Actor state).
]]
type LuaStateProxy = {
    -- Identifier for this Lua state (read-only).
    Id: number,
    -- Whether this state was created for use by Actors (read-only).
    IsActorState: boolean,
    -- Generic event for communication between Lua states.
    Event: CustomConnection,
    --[[
        Returns Actor instances associated with this Lua state.
        @param self LuaStateProxy -- The Lua state.
        @return { Actor } -- Actors using this state.
    ]]
    GetActors: (self: LuaStateProxy) -> { Actor },
    --[=[
        Schedules source code to run on this Lua state.
        @param self LuaStateProxy -- The Lua state.
        @param source string -- Source code to execute.
        @param ...any -- Arguments forwarded to the executed code.
        @autocomplete "LuaStateProxy:Execute([[\n--!check\n$0\n]])"
    ]=]
    Execute: (self: LuaStateProxy, source: string, ...any) -> (),
}

--[[
    Constructor for LuaStateProxy. Returns a proxy for the current Lua state.
]]
type LuaStateProxyLibrary = {
    --[[
        Creates a LuaStateProxy for the current Lua state.
        @return LuaStateProxy? -- The current Lua state proxy, or nil.
    ]]
    new: () -> LuaStateProxy?,
}
declare LuaStateProxy: LuaStateProxyLibrary
--#endregion

--#region Actors
--[[
    A receiver for actor communication channels created by create_comm_channel.
]]
type ChannelReceiver = {
    -- Signal fired when a message is received on this channel.
    Event: RBXScriptSignal<any>,
    --[[
        Connects a callback to this channel.
        @param self ChannelReceiver -- The channel receiver.
        @param f (T...) -> () -- The callback.
        @return CustomConnectionSignal -- The connection.
    ]]
    connect: <T...>(self: ChannelReceiver, f: (T...) -> ()) -> CustomConnectionSignal,
    -- Underlying BindableEvent used by the channel.
    Internal: BindableEvent,
}

--[[
    Creates a communication channel between the main Luau state and Actor states.
    @return (number, ChannelReceiver) -- The channel ID and associated receiver.
]]
declare function create_comm_channel(): (number, ChannelReceiver)

--[[
    Retrieves the BindableEvent for a communication channel.
    @param id number -- The channel ID.
    @return BindableEvent -- The communication channel's event.
]]
declare function get_comm_channel(id: number): BindableEvent

--[[
    Returns the Actor associated with the current Luau state, if any.
    @return Actor? -- The current actor, or nil.
]]
declare function get_current_actor(): Actor?

--[[
    Returns all Actor instances in the game.
    @return { Actor } -- All Actor instances.
]]
declare function getactors(): { Actor }

--[[
    Returns LuaStateProxy objects for all actor states.
    @return { LuaStateProxy } -- All actor Lua states.
]]
declare function getactorstates(): { LuaStateProxy }

--[[
    Returns the LuaStateProxy for the main game state.
    @return LuaStateProxy? -- The game Lua state.
]]
declare function getgamestate(): LuaStateProxy?

--[[
    Returns the LuaStateProxy for an actor or script.
    @param actor_or_script (Actor | GenericScript | Script)? -- The actor or script to inspect.
    @return LuaStateProxy? -- The associated Lua state.
]]
declare function getluastate(actor_or_script: (Actor | GenericScript | Script)?): LuaStateProxy?

--[[
    Checks whether the current execution context is running in parallel (on an Actor).
    @return boolean -- Whether running in parallel.
]]
declare function isparallel(): boolean

--[[
    Alias for isparallel.
]]
declare function is_parallel(): boolean

--[=[
    Runs a string of source code on a specific Actor's parallel Luau state.
    @param actor Actor -- The Actor to run code on.
    @param script string -- The source code to execute.
    @param ...any -- Arguments to pass to the executed code.
    @autocomplete "run_on_actor(${1:actor}, [[\n--!check\n$0\n]])"
]=]
declare function run_on_actor(actor: Actor, script: string, ...: any): ()

--[=[
    Alias for run_on_actor.
    @autocomplete "runonactor(${1:actor}, [[\n--!check\n$0\n]])"
]=]
declare function runonactor(actor: Actor, script: string, ...: any): ()

--[=[
    Runs a string of source code on a specific thread.
    @param thread thread -- The thread to run code on.
    @param script string -- The source code to execute.
    @param ...any -- Arguments to pass to the executed code.
    @autocomplete "run_on_thread(${1:thread}, [[\n--!check\n$0\n]])"
]=]
declare function run_on_thread(thread: thread, script: string, ...: any): ()

--[=[
    Alias for run_on_thread.
    @autocomplete "runonthread(${1:thread}, [[\n--!check\n$0\n]])"
]=]
declare function runonthread(thread: thread, script: string, ...: any): ()

--[[
    Returns threads associated with actors.
    @return { thread } -- Actor threads.
]]
declare function getactorthreads(): { thread }

--[[
    Returns Actor instances that have been deleted but are still in memory.
    @return { Actor } -- Deleted actors.
]]
declare function getdeletedactors(): { Actor }

--[[
    Fired when a new actor Lua state is created. The callback receives the new LuaStateProxy.
]]
declare on_actor_state_created: CustomConnection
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
    -- Synchronous HTTP POST request.
    HttpPost: (self: typeof(game), url: string, data: string, synchronous: boolean?, httpRequestType: typeof(Enum.HttpRequestType)?, doNotAllowDiabolicalMode: boolean?) -> string,
    -- Asynchronous HTTP GET request.
    HttpGetAsync: (self: typeof(game), url: string, httpRequestType: typeof(Enum.HttpRequestType)?) -> string,
    -- Asynchronous HTTP POST request.
    HttpPostAsync: (self: typeof(game), url: string, data: string, httpRequestType: typeof(Enum.HttpRequestType)?) -> string,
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

--[[
    Alias for getfflag.
    @param fflag string -- The name of the FFlag.
    @return string -- The FFlag value.
]]
declare function getfastflag(fflag: string): string

--[[
    Returns the type of a Roblox FFlag.
    @param fflag string -- The name of the FFlag.
    @return string -- The FFlag type.
]]
declare function getfflagtype(fflag: string): string

--[[
    Alias for getfflagtype.
]]
declare function getfastflagtype(fflag: string): string

--[[
    Alias for setfflag.
]]
declare function setfastflag(fflag: string, value: any): ()

--[[
    Returns the current process identifier.
    @return number -- The process identifier.
]]
declare function get_process_identifier(): number

--[[
    Returns the current FPS cap.
    @return number -- The FPS cap.
]]
declare function getfpscap(): number

--[[
    Returns the hardware identifier of the current machine.
    @return string -- The hardware ID.
]]
declare function gethwid(): string

--[[
    Performs an HTTP GET request.
]]
declare httpget:
    ((url: string, synchronous: boolean?, httpRequestType: typeof(Enum.HttpRequestType)?, doNotAllowDiabolicalMode: boolean?) -> string)
    & ((self: any?, url: string) -> string)

--[[
    Alias for httpget.
]]
declare http_get:
    ((url: string, synchronous: boolean?, httpRequestType: typeof(Enum.HttpRequestType)?, doNotAllowDiabolicalMode: boolean?) -> string)
    & ((self: any?, url: string) -> string)

--[[
    Performs an HTTP POST request.
    @param url string -- The URL to post to.
    @param data string -- The request body.
    @return string -- The response body.
]]
declare function httppost(url: string, data: string, synchronous: boolean?, httpRequestType: typeof(Enum.HttpRequestType)?, doNotAllowDiabolicalMode: boolean?): string

--[[
    Alias for httppost.
]]
declare function http_post(url: string, data: string, synchronous: boolean?, httpRequestType: typeof(Enum.HttpRequestType)?, doNotAllowDiabolicalMode: boolean?): string

--[[
    Loads assets by content ID, returning the resulting instances.
    @param self any? -- Optional DataModel self argument.
    @param asset string -- The asset ID or URL.
    @return { Instance } -- The loaded instances.
]]
declare function getobjects(self: any?, asset: string): { Instance }

--[[
    Options for saveinstance / saveplace.
]]
type SaveInstanceOptions = {
    FilePath: string,
    IgnoreArchivable: boolean,
    SavePlayerCharacters: boolean,
    SavePlayers: boolean,
    DisableCompression: boolean,
    DecompileScripts: boolean,
    SaveNonCreatable: boolean,
    SaveNilInstances: boolean,
    CopyToClipboard: boolean,
    IgnoreList: { Instance },
    DecompilerOptions: any,
}
type SaveInstanceOptionsLibrary = {
    new: () -> SaveInstanceOptions,
}
declare SaveInstanceOptions: SaveInstanceOptionsLibrary

--[[
    Saves an instance (or list of instances) to a file.
    @param root Instance | { Instance } -- The instance(s) to save.
    @param options SaveInstanceOptions? -- Optional save options.
]]
declare function saveinstance(root: Instance | { Instance }, options: SaveInstanceOptions?): ()

--[[
    Saves the current place using saveinstance options.
    @param options SaveInstanceOptions? -- Optional save options.
]]
declare function saveplace(options: SaveInstanceOptions?): ()

declare game: DataModel & ExtraDataModel
--#endregion

--#region Http
--[[
    HTTP helpers for sending requests and reading the host IP.
]]
type http = {
    --[[
        Sends an HTTP request with the given options.
        @param options Request -- The request configuration.
        @return Response -- The response object.
    ]]
    request: (options: Request) -> Response,
    --[[
        Returns the host IP address.
        @return string -- The host IP.
    ]]
    gethostip: () -> string,
    --[[
        Alias for gethostip.
        @return string -- The host IP.
    ]]
    gethost_ip: () -> string,
}
declare http: http

--[[
    Returns the host IP address.
    @return string -- The host IP.
]]
declare function gethostip(): string

--[[
    Alias for gethostip.
]]
declare function gethost_ip(): string

--[[
    Alias for request.
]]
declare function httprequest(options: Request): Response

--[[
    Alias for request.
]]
declare function http_request(options: Request): Response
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
    Alias for setthreadidentity.
    @param id number -- The identity level to set.
]]
declare function setthreadcontext(id: number): ()

--[[
    Alias for setidentity.
    @return number -- The current thread identity.
]]
declare function setidentity(): number

--[[
    Retrieves a binary string property value from an Instance.
    @param instance Instance -- The Instance that owns the property.
    @param property string -- The property name.
    @param base64 boolean? -- Whether to return the value as Base64.
    @return string -- The property value.
]]
declare function getbspval(instance: Instance, property: string, base64: boolean?): string

--[[
    Retrieves physical collision data from a TriangleMeshPart.
    @param trianglemeshpart Instance -- The mesh part to inspect.
    @return (string, string) -- Collision data.
]]
declare function getpcd(trianglemeshpart: Instance): (string, string)

--[[
    Returns the hold duration of a ProximityPrompt.
    @param proximityprompt ProximityPrompt -- The prompt to inspect.
    @return number -- The hold duration.
]]
declare function getproximitypromptduration(proximityprompt: ProximityPrompt): number

--[[
    Sets the hold duration of a ProximityPrompt.
    @param proximityprompt ProximityPrompt -- The prompt to modify.
    @param duration number -- The hold duration to set.
]]
declare function setproximitypromptduration(proximityprompt: ProximityPrompt, duration: number): ()

--[[
    Returns the current simulation radius.
    @return number -- The simulation radius.
]]
declare function getsimulationradius(): number

--[[
    Sets the current simulation radius.
    @param simulationradius number -- The simulation radius to set.
]]
declare function setsimulationradius(simulationradius: number): ()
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
    Checks whether a given signal can be replicated.
    @param signal RBXScriptSignal<T...> -- The signal to check.
    @return boolean -- Whether the signal can be replicated.
]]
declare function cansignalreplicate<T...>(signal: RBXScriptSignal<T...>): boolean

--[[
    Enables or disables a Connection.
    @param connection Connection -- The connection to modify.
    @param enabled boolean -- Whether the connection should be enabled.
]]
declare function setconnectionenabled(connection: Connection, enabled: boolean): ()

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
    Queues code to be executed after a teleport.
    @param code string -- The code to execute after teleport.
]]
declare function queue_on_teleport(code: string): ()

--[[
    Clears queued teleport scripts.
]]
declare function clearteleportqueue(): ()

--[[
    Alias for clearteleportqueue.
]]
declare function clear_teleport_queue(): ()

--[[
    Alias for clearteleportqueue.
]]
declare function clearqueueonteleport(): ()

--[[
    Replicates a signal to the server with the provided arguments.
    @param signal RBXScriptSignal<T...> -- The signal to replicate.
    @param ... T... -- Arguments to pass to the signal.
]]
declare function replicatesignal<T...>(signal: RBXScriptSignal<T...>, ...: T...): ()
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
    -- Whether the WebSocket connection is closed.
    IsClosed: boolean,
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

--#region RakNet
--[[
    A RakNet packet intercepted by send/receive hooks.
]]
type RakNetPacket = {
    -- Packet payload as a buffer.
    AsBuffer: buffer,
    -- Packet payload as a string.
    AsString: string,
    -- Packet payload as an array of bytes.
    AsArray: { number },
    -- The ID of the packet.
    PacketId: number,
    -- The priority of the packet.
    Priority: number,
    -- The reliability mode of the packet.
    Reliability: number,
    -- Ordering channel used for ordered traffic.
    OrderingChannel: number,
    -- Size of the packet data.
    Size: number,
    --[[
        Sets the packet's payload.
        @param self RakNetPacket -- The packet.
        @param data buffer | string | { number } -- The new payload.
    ]]
    SetData: (self: RakNetPacket, data: buffer | string | { number }) -> (),
    --[[
        Blocks the packet from being sent or received.
        @param self RakNetPacket -- The packet to block.
    ]]
    Block: (self: RakNetPacket) -> (),
}
type raknet = {
    --[[
        Registers a callback that runs before a RakNetPacket is sent.
        @param hook (packet: RakNetPacket) -> () -- The send hook.
    ]]
    add_send_hook: (hook: (packet: RakNetPacket) -> ()) -> (),
    --[[
        Removes a previously registered send hook.
        @param hook (packet: RakNetPacket) -> () -- The hook to remove.
    ]]
    remove_send_hook: (hook: (packet: RakNetPacket) -> ()) -> (),
    --[[
        Registers a callback that runs before a RakNetPacket is received.
        @param callback (packet: RakNetPacket) -> () -- The receive hook.
    ]]
    add_receive_hook: (callback: (packet: RakNetPacket) -> ()) -> (),
    --[[
        Removes a previously registered receive hook.
        @param callback (packet: RakNetPacket) -> () -- The hook to remove.
    ]]
    remove_receive_hook: (callback: (packet: RakNetPacket) -> ()) -> (),
    --[[
        Sends a packet with a payload, priority, reliability, and ordering channel.
        @param data buffer | string | { number } -- The packet payload.
        @param priority number? -- Packet priority.
        @param reliability number? -- Reliability mode.
        @param ordering_channel number? -- Ordering channel.
    ]]
    send: (data: buffer | string | { number }, priority: number?, reliability: number?, ordering_channel: number?) -> (),
    --[[
        Returns whether RakNet hooks are currently enabled.
        @return boolean -- Whether raknet is enabled.
    ]]
    is_enabled: () -> boolean,
}
declare raknet: raknet
--#endregion

--#region Regex
--[[
    A match result returned by Regex:Match / :MatchMany.
]]
type RegexMatch = { [any]: any }
type Regex = {
    --[[
        Matches contents against the pattern and returns the first match.
        @param self Regex -- The regex.
        @param contents string -- The string to search.
        @return RegexMatch? -- The first match, or nil.
    ]]
    Match: (self: Regex, contents: string) -> RegexMatch?,
    --[[
        Matches contents against the pattern and returns all matches.
        @param self Regex -- The regex.
        @param contents string -- The string to search.
        @return { RegexMatch } -- All matches.
    ]]
    MatchMany: (self: Regex, contents: string) -> { RegexMatch },
    --[[
        Replaces the first match in contents with the replacement string.
        @param self Regex -- The regex.
        @param contents string -- The string to search.
        @param replacement string -- The replacement text.
        @return string -- The resulting string.
    ]]
    Replace: (self: Regex, contents: string, replacement: string) -> string,
}
type RegexLibrary = {
    --[[
        Constructs a new Regex object using the specified pattern.
        @param pattern string -- The regular expression pattern.
        @return Regex -- The compiled regex.
    ]]
    new: (pattern: string) -> Regex,
    --[[
        Escapes a string for use in a regular expression.
        @param contents string -- The string to escape.
        @return string -- The escaped string.
    ]]
    Escape: (contents: string) -> string,
}
declare Regex: RegexLibrary
--#endregion

--#region Syn
--[[
    Toast notification types for syn.toast_notification.
]]
type SynToastType = "Success" | "Error" | "Warning" | "Info" | "Question"

--[[
    A single spoofed call-stack frame for syn.trampoline_call.
    These values do not need to match debug.getinfo; they are fully customizable.
    If `func` is set, it overrides all other fields except `currentline`.
]]
type TrampolineCallStackEntry = {
    -- The currently executing line of code.
    currentline: number?,
    -- The function's environment.
    env: AnyTable?,
    -- The 'source' field returned by debug.getinfo.
    source: string?,
    -- The function's name.
    name: string?,
    -- The number of parameters in the function.
    numparams: number?,
    -- Whether this function takes variadic arguments.
    is_vararg: BooleanNumber?,
    -- A function to copy all information from (overrides other fields except currentline).
    func: AnyFunction?,
}

--[[
    Thread options for syn.trampoline_call.
    The `thread` field presets script, identity, and env from that thread; those can still be overridden.
]]
type TrampolineCallThreadOptions = {
    -- The script attached to the thread.
    script: GenericScript?,
    -- The identity of the new state.
    identity: number?,
    -- The global environment of the new thread.
    env: AnyTable?,
    -- A thread used as the parent.
    thread: thread?,
}

--[[
    Options for syn.toast_notification.
]]
type ToastNotificationOptions = {
    -- Toast type (required).
    Type: SynToastType,
    -- How long the notification should last, in seconds (default: 5).
    Duration: number?,
    -- The notification's title (required).
    Title: string,
    -- The notification's content (required).
    Content: string,
    -- Overrides the icon color (varies by Type).
    IconColor: Color3?,
}

type syn = {
    --[[
        Alias for trampoline_call.
        Proxies a call to a Lua function with the given call stack and thread options.

        @param target AnyFunction -- The function to call.
        @param call_stack { TrampolineCallStackEntry } -- Spoofed call stack frames.
        @param thread_options TrampolineCallThreadOptions -- Spoofed thread identity/environment.
        @param ...any -- Arguments forwarded to target.
        @return (boolean, ...any) -- Success flag and return values, or an error string.
    ]]
    trampoline_call: (target: AnyFunction, call_stack: { TrampolineCallStackEntry }, thread_options: TrampolineCallThreadOptions, ...any) -> (boolean, ...any),

    --[[
        Alias for trampoline_call.
        Proxies a call to a Lua function with the given call stack and thread options.

        @param target AnyFunction -- The function to call.
        @param call_stack { TrampolineCallStackEntry } -- Spoofed call stack frames.
        @param thread_options TrampolineCallThreadOptions -- Spoofed thread identity/environment.
        @param ...any -- Arguments forwarded to target.
        @return (boolean, ...any) -- Success flag and return values, or an error string.
    ]]
    trampolinecall: (target: AnyFunction, call_stack: { TrampolineCallStackEntry }, thread_options: TrampolineCallThreadOptions, ...any) -> (boolean, ...any),

    --[=[
        Schedules source to run on an Actor's Lua state.
        @param actor Actor -- The actor to run on.
        @param source string -- Source code to execute.
        @param ...any -- Arguments forwarded to the executed code.
        @return boolean -- Whether the run was scheduled.
        @autocomplete "syn.run_on_actor(${1:actor}, [[\n--!check\n$0\n]])"
    ]=]
    run_on_actor: (actor: Actor, source: string, ...any) -> boolean,
    --[=[
        Alias for run_on_actor.
        @autocomplete "syn.runonactor(${1:actor}, [[\n--!check\n$0\n]])"
    ]=]
    runonactor: (actor: Actor, source: string, ...any) -> boolean,

    --[[
        Returns the current thread identity.
        @return number -- The thread identity.
    ]]
    get_thread_identity: () -> number,
    -- Alias for get_thread_identity.
    getthreadidentity: () -> number,
    --[[
        Sets the current thread identity.
        @param identity number -- The identity to set.
    ]]
    set_thread_identity: (identity: number) -> (),
    -- Alias for set_thread_identity.
    setthreadidentity: (identity: number) -> (),

    --[[
        Displays a toast notification in the internal UI.
        @param options ToastNotificationOptions -- Notification title, content, type, and optional duration/color.
    ]]
    toast_notification: (options: ToastNotificationOptions) -> (),
    -- Alias for toast_notification.
    toastnotification: (options: ToastNotificationOptions) -> (),

    --[[
        Terminates the current process.
    ]]
    kill_process: () -> (),
    -- Alias for kill_process.
    killprocess: () -> (),

    --[[
        Queues source to execute after a teleport completes.
        @param script string -- The code to run after teleport.
    ]]
    queue_on_teleport: (script: string) -> (),
    -- Alias for queue_on_teleport.
    queueonteleport: (script: string) -> (),
    --[[
        Clears scripts queued by queue_on_teleport.
    ]]
    clear_teleport_queue: () -> (),
    -- Alias for clear_teleport_queue.
    clearteleportqueue: () -> (),

    --[[
        Protects a GUI instance from game scripts (deprecated; parents into gethui()).
        @param target Instance -- The GUI to protect.
    ]]
    protect_gui: (target: Instance) -> (),
    -- Alias for protect_gui.
    protectgui: (target: Instance) -> (),
    --[[
        Disables parent-redirection previously applied by protect_gui.
        @param target Instance -- The GUI to unprotect.
    ]]
    unprotect_gui: (target: Instance) -> (),
    -- Alias for unprotect_gui.
    unprotectgui: (target: Instance) -> (),

    --[[
        Returns the AuroraService instance.
        @return Instance -- AuroraService.
    ]]
    get_auroraservice: () -> Instance,
    -- Alias for get_auroraservice.
    getauroraservice: () -> Instance,

    --[[
        Sends an HTTP request.
        @param options Request -- The request configuration.
        @return Response -- The response object.
    ]]
    request: (options: Request) -> Response,
    -- Secure off-thread hooking library (same as the global `oth`).
    oth: oth,
    -- Cryptography library (same as the global `crypt`).
    crypt: crypt,
    -- Fired when a new actor Lua state is created.
    on_actor_state_created: CustomConnection,
}
declare syn: syn

--[[
    Proxies a call to a Lua function with the given call stack and thread options.

    @param target AnyFunction -- The function to call.
    @param call_stack { TrampolineCallStackEntry } -- Spoofed call stack frames.
    @param thread_options TrampolineCallThreadOptions -- Spoofed thread identity/environment.
    @param ...any -- Arguments forwarded to target.
    @return (boolean, ...any) -- Success flag and return values, or an error string.
]]
declare function trampoline_call(target: AnyFunction, call_stack: { TrampolineCallStackEntry }, thread_options: TrampolineCallThreadOptions, ...: any): (boolean, ...any)

--[[
    Alias for trampoline_call / syn.trampoline_call.
]]
declare function trampolinecall(target: AnyFunction, call_stack: { TrampolineCallStackEntry }, thread_options: TrampolineCallThreadOptions, ...: any): (boolean, ...any)
--#endregion

--#region ImGui
--[[
    A mutable string buffer used by ImGui text inputs.
]]
type ImGuiStringBuffer = {
    -- Current buffer contents.
    Text: string,
    --[[
        Replaces the buffer contents.
        @param self ImGuiStringBuffer -- The buffer.
        @param text string -- The new text.
    ]]
    SetText: (self: ImGuiStringBuffer, text: string) -> (),
    --[[
        Returns the current buffer contents.
        @param self ImGuiStringBuffer -- The buffer.
        @return string -- The current text.
    ]]
    GetText: (self: ImGuiStringBuffer) -> string,
    --[[
        Clears the buffer to an empty string.
        @param self ImGuiStringBuffer -- The buffer.
    ]]
    Clear: (self: ImGuiStringBuffer) -> (),
}
type ImGuiStringBufferConstructor = {
    --[[
        Creates a new string buffer.
        @param initial_text string? -- Optional starting text.
        @return ImGuiStringBuffer -- The new buffer.
    ]]
    new: (initial_text: string?) -> ImGuiStringBuffer,
}

--[[
    An ImGui font object.
]]
type ImGuiFont = {
    --[[
        Returns the font scale.
        @param self ImGuiFont -- The font.
        @return number -- The current scale.
    ]]
    GetScale: (self: ImGuiFont) -> number,
    --[[
        Sets the font scale.
        @param self ImGuiFont -- The font.
        @param scale number -- The scale to apply.
    ]]
    SetScale: (self: ImGuiFont, scale: number) -> (),
    --[[
        Returns whether the font atlas is loaded.
        @param self ImGuiFont -- The font.
        @return boolean -- Whether the font is loaded.
    ]]
    IsLoaded: (self: ImGuiFont) -> boolean,
    --[[
        Returns whether the font atlas needs to be rebuilt.
        @param self ImGuiFont -- The font.
        @return boolean -- Whether the font is dirty.
    ]]
    IsDirty: (self: ImGuiFont) -> boolean,
}

--[[
    An image loaded for use with ImGui.Image / ImGui.ImageButton.
]]
type ImGuiImage = {
    -- Image width in pixels.
    Width: number,
    -- Image height in pixels.
    Height: number,
    --[[
        Returns whether the image has finished loading.
        @param self ImGuiImage -- The image.
        @return boolean -- Whether the image is loaded.
    ]]
    IsLoaded: (self: ImGuiImage) -> boolean,
}

--[[
    A texture accepted by ImGui.Image / ImGui.ImageButton.
]]
type ImGuiTexture = ImGuiImage | number

--[[
    Window flags passed to ImGui.Begin.
]]
type ImGuiWindowFlags = number
--[[
    Child window flags passed to ImGui.BeginChild.
]]
type ImGuiChildFlags = number
--[[
    Condition flags for SetNextWindowPos / SetNextWindowSize (Always, Once, FirstUseEver, Appearing).
]]
type ImGuiCond = number
--[[
    Flags for color widgets (ColorButton, ColorPicker3).
]]
type ImGuiColorEditFlags = number
--[[
    Flags for InputText / InputTextMultiline / InputTextWithHint.
]]
type ImGuiInputTextFlags = number
--[[
    Flags for Selectable.
]]
type ImGuiSelectableFlags = number
--[[
    Flags for BeginCombo / Combo.
]]
type ImGuiComboFlags = number
--[[
    Flags for TreeNode / CollapsingHeader.
]]
type ImGuiTreeNodeFlags = number
--[[
    Flags for BeginPopup / OpenPopup.
]]
type ImGuiPopupFlags = number
--[[
    Flags for TabItemButton.
]]
type ImGuiTabItemFlags = number
--[[
    Flags for ButtonEx / InvisibleButton / ArrowButtonEx.
]]
type ImGuiButtonFlags = number
--[[
    Flags for SliderFloat / SliderInt / SliderAngle.
]]
type ImGuiSliderFlags = number
--[[
    Color style index used with PushStyleColor.
]]
type ImGuiCol = number

--[[
    Immediate-mode ImGui bindings. Widgets must be submitted from an OnRender callback.
]]
type ImGui = {
    --[[
        Square button with an arrow.
        @param id string -- Widget id.
        @param dir number -- Arrow direction.
        @return boolean -- Whether the button was pressed.
    ]]
    ArrowButton: (id: string, dir: number) -> boolean,
    --[[
        Arrow button with explicit size and button flags.
        @param id string -- Widget id.
        @param dir number -- Arrow direction.
        @param size Vector2 -- Button size.
        @param flags ImGuiButtonFlags? -- Optional button flags.
        @return boolean -- Whether the button was pressed.
    ]]
    ArrowButtonEx: (id: string, dir: number, size: Vector2, flags: ImGuiButtonFlags?) -> boolean,
    --[[
        Begins a window. Call End after submitting contents. If `open` is passed, a close button is shown.
        @param name string -- Window title / id.
        @param open boolean? -- Optional open state; a close widget is shown when provided.
        @param flags ImGuiWindowFlags? -- Optional window flags.
        @return (boolean, boolean?) -- Whether to draw contents, and the updated open state if provided.
    ]]
    Begin: (name: string, open: boolean?, flags: ImGuiWindowFlags?) -> (boolean, boolean?),
    --[[
        Begins a scrolling child region. Call EndChild after submitting contents.
        @param id string -- Child id.
        @param size Vector2? -- Child size (0 uses remaining space).
        @param flags ImGuiChildFlags? -- Optional child flags.
        @return boolean -- Whether to draw contents.
    ]]
    BeginChild: (id: string, size: Vector2?, flags: ImGuiChildFlags?) -> boolean,
    --[[
        Begins a combo box popup. Call EndCombo if this returns true.
        @param label string -- Combo label.
        @param preview_value string -- Preview text shown when closed.
        @param flags ImGuiComboFlags? -- Optional combo flags.
        @return boolean -- Whether the combo is open.
    ]]
    BeginCombo: (label: string, preview_value: string, flags: ImGuiComboFlags?) -> boolean,
    --[[
        Begins a tooltip only if the last item is hovered.
        @param id string? -- Optional tooltip id.
        @param flags number? -- Optional flags.
        @return boolean -- Whether the tooltip was begun.
    ]]
    BeginItemTooltip: (id: string?, flags: number?) -> boolean,
    --[[
        Begins a list box. Call EndListBox if this returns true.
        @param label string -- List box label.
        @param size Vector2? -- Optional size.
        @return boolean -- Whether the list box was begun.
    ]]
    BeginListBox: (label: string, size: Vector2?) -> boolean,
    --[[
        Begins a menu in a menu bar. Call EndMenu if this returns true.
        @param label string -- Menu label.
        @param enabled boolean? -- Whether the menu is enabled (default: true).
        @return boolean -- Whether the menu is open.
    ]]
    BeginMenu: (label: string, enabled: boolean?) -> boolean,
    --[[
        Begins a menu bar at the top of the current window. Call EndMenuBar if this returns true.
        @return boolean -- Whether the menu bar was begun.
    ]]
    BeginMenuBar: () -> boolean,
    --[[
        Begins a popup identified by id. Call EndPopup if this returns true.
        @param id string -- Popup id.
        @param flags ImGuiPopupFlags? -- Optional popup flags.
        @return boolean -- Whether the popup is open.
    ]]
    BeginPopup: (id: string, flags: ImGuiPopupFlags?) -> boolean,
    --[[
        Begins a tooltip window. Call EndTooltip if this returns true.
        @return boolean -- Whether the tooltip was begun.
    ]]
    BeginTooltip: () -> boolean,
    --[[
        Begins a tooltip with extra flags.
        @param flags number? -- Optional tooltip flags.
        @return boolean -- Whether the tooltip was begun.
    ]]
    BeginTooltipEx: (flags: number?) -> boolean,
    --[[
        Begins a hidden tooltip (used for measurement / internal layout).
        @return boolean -- Whether the tooltip was begun.
    ]]
    BeginTooltipHidden: () -> boolean,
    --[[
        Clickable button. Returns true when pressed.
        @param label string -- Button label.
        @param size Vector2? -- Optional size (zero uses label size).
        @return boolean -- Whether the button was pressed.
    ]]
    Button: (label: string, size: Vector2?) -> boolean,
    --[[
        Button with explicit flags.
        @param label string -- Button label.
        @param size Vector2? -- Optional size.
        @param flags ImGuiButtonFlags? -- Optional button flags.
        @return boolean -- Whether the button was pressed.
    ]]
    ButtonEx: (label: string, size: Vector2?, flags: ImGuiButtonFlags?) -> boolean,
    --[[
        Calculates the size of text at the given font size.
        @param size number -- Unused/legacy size argument.
        @param font_size number -- Font size used for measurement.
        @param text string -- Text to measure.
        @param wrap_width number? -- Optional wrap width.
        @return Vector2 -- The text size.
    ]]
    CalcTextSize: (size: number, font_size: number, text: string, wrap_width: number?) -> Vector2,
    --[[
        Checkbox widget.
        @param label string -- Checkbox label.
        @param v boolean -- Current checked state.
        @return (boolean, boolean) -- Whether the value changed, and the new value.
    ]]
    Checkbox: (label: string, v: boolean) -> (boolean, boolean),
    --[[
        Collapsible header. Does not require TreePop.
        @param label string -- Header label.
        @param flags ImGuiTreeNodeFlags? -- Optional tree flags.
        @return boolean -- Whether the header is open.
    ]]
    CollapsingHeader: (label: string, flags: ImGuiTreeNodeFlags?) -> boolean,
    --[[
        Colored square that can be clicked to open a picker.
        @param label string -- Widget id / label.
        @param col Color3 -- Display color.
        @param flags ImGuiColorEditFlags? -- Optional color flags.
        @param size Vector2? -- Optional button size.
        @return boolean -- Whether the button was pressed.
    ]]
    ColorButton: (label: string, col: Color3, flags: ImGuiColorEditFlags?, size: Vector2?) -> boolean,
    --[[
        RGB color picker.
        @param label string -- Widget label.
        @param col Color3 -- Current color.
        @param flags ImGuiColorEditFlags? -- Optional color flags.
        @return Color3 -- The updated color.
    ]]
    ColorPicker3: (label: string, col: Color3, flags: ImGuiColorEditFlags?) -> Color3,
    --[[
        Combo box from a list of strings.
        @param label string -- Combo label.
        @param current_item number -- Currently selected index.
        @param items { string } -- Selectable items.
        @param popup_max_height_in_items number? -- Max visible items in the popup.
        @return (boolean, number) -- Whether the selection changed, and the new index.
    ]]
    Combo: (label: string, current_item: number, items: { string }, popup_max_height_in_items: number?) -> (boolean, number),
    --[[
        Ends a window started with Begin.
    ]]
    End: () -> (),
    --[[
        Ends a child region started with BeginChild.
    ]]
    EndChild: () -> (),
    --[[
        Ends a combo started with BeginCombo.
    ]]
    EndCombo: () -> (),
    --[[
        Ends a list box started with BeginListBox.
    ]]
    EndListBox: () -> (),
    --[[
        Ends a menu started with BeginMenu.
    ]]
    EndMenu: () -> (),
    --[[
        Ends a menu bar started with BeginMenuBar.
    ]]
    EndMenuBar: () -> (),
    --[[
        Ends a popup started with BeginPopup.
    ]]
    EndPopup: () -> (),
    --[[
        Ends a tooltip started with BeginTooltip.
    ]]
    EndTooltip: () -> (),
    --[[
        Packs a Color3 (and optional alpha multiplier) into an ImGui U32 color.
        @param col Color3 -- Color to pack.
        @param alpha_mul number? -- Optional alpha multiplier.
        @return number -- Packed color.
    ]]
    GetColorU32: (col: Color3, alpha_mul: number?) -> number,
    --[[
        Returns the current cursor position in window coordinates.
        @return Vector2 -- Cursor position.
    ]]
    GetCursorPos: () -> Vector2,
    --[[
        Returns the current font.
        @return ImGuiFont -- The active font.
    ]]
    GetFont: () -> ImGuiFont,
    --[[
        Returns the current window position in screen coordinates.
        @return Vector2 -- Window position.
    ]]
    GetWindowPos: () -> Vector2,
    --[[
        Returns the current window size.
        @return Vector2 -- Window size.
    ]]
    GetWindowSize: () -> Vector2,
    --[[
        Draws an image.
        @param texture ImGuiTexture -- Image or texture id.
        @param size Vector2 -- Display size.
        @param uv0 Vector2? -- UV min (default: 0, 0).
        @param uv1 Vector2? -- UV max (default: 1, 1).
        @param bg_col Color3? -- Optional background color.
        @param tint_col Color3? -- Optional tint color.
    ]]
    Image: (texture: ImGuiTexture, size: Vector2, uv0: Vector2?, uv1: Vector2?, bg_col: Color3?, tint_col: Color3?) -> (),
    --[[
        Clickable image button.
        @param texture ImGuiTexture -- Image or texture id.
        @param size Vector2 -- Display size.
        @param uv0 Vector2? -- UV min (default: 0, 0).
        @param uv1 Vector2? -- UV max (default: 1, 1).
        @param bg_col Color3? -- Optional background color.
        @param tint_col Color3? -- Optional tint color.
        @return boolean -- Whether the button was pressed.
    ]]
    ImageButton: (texture: ImGuiTexture, size: Vector2, uv0: Vector2?, uv1: Vector2?, bg_col: Color3?, tint_col: Color3?) -> boolean,
    --[[
        Moves the cursor to the right by indent_w (or the current indent spacing).
        @param indent_w number? -- Optional indent width.
    ]]
    Indent: (indent_w: number?) -> (),
    --[[
        Single-line text input.
        @param label string -- Widget label.
        @param buf string | ImGuiStringBuffer -- Current text or buffer.
        @param flags ImGuiInputTextFlags? -- Optional input flags.
        @return (boolean, string) -- Whether the text changed, and the new text.
    ]]
    InputText: (label: string, buf: string | ImGuiStringBuffer, flags: ImGuiInputTextFlags?) -> (boolean, string),
    --[[
        Multi-line text input.
        @param label string -- Widget label.
        @param buf string | ImGuiStringBuffer -- Current text or buffer.
        @param size Vector2? -- Optional input size.
        @param flags ImGuiInputTextFlags? -- Optional input flags.
        @return (boolean, string) -- Whether the text changed, and the new text.
    ]]
    InputTextMultiline: (label: string, buf: string | ImGuiStringBuffer, size: Vector2?, flags: ImGuiInputTextFlags?) -> (boolean, string),
    --[[
        Single-line text input with placeholder hint text.
        @param label string -- Widget label.
        @param hint string -- Placeholder shown when empty.
        @param buf string | ImGuiStringBuffer -- Current text or buffer.
        @param flags ImGuiInputTextFlags? -- Optional input flags.
        @return (boolean, string) -- Whether the text changed, and the new text.
    ]]
    InputTextWithHint: (label: string, hint: string, buf: string | ImGuiStringBuffer, flags: ImGuiInputTextFlags?) -> (boolean, string),
    --[[
        Invisible hit-box button.
        @param label string -- Widget id.
        @param size Vector2 -- Hit-box size.
        @param flags ImGuiButtonFlags? -- Optional button flags.
        @return (boolean, boolean) -- Whether pressed, and whether hovered/held as applicable.
    ]]
    InvisibleButton: (label: string, size: Vector2, flags: ImGuiButtonFlags?) -> (boolean, boolean),
    --[[
        Returns whether the last item was clicked.
        @param mouse_button number? -- Mouse button index (default: left).
        @return boolean -- Whether the item was clicked.
    ]]
    IsItemClicked: (mouse_button: number?) -> boolean,
    --[[
        Loads image bytes into an ImGuiImage.
        @param data string -- Raw image bytes.
        @return ImGuiImage? -- The loaded image, or nil on failure.
    ]]
    LoadImage: (data: string) -> ImGuiImage?,
    --[[
        Menu item inside a BeginMenu.
        @param label string -- Item label.
        @param shortcut string? -- Optional shortcut hint.
        @param selected boolean? -- Optional selected state.
        @param enabled boolean? -- Whether the item is enabled (default: true).
        @return (boolean, boolean) -- Whether activated, and the updated selected state.
    ]]
    MenuItem: (label: string, shortcut: string?, selected: boolean?, enabled: boolean?) -> (boolean, boolean),
    --[[
        Registers a callback that runs every ImGui frame. Submit widgets from this callback.
        @param callback () -> () -- Render callback.
    ]]
    OnRender: (callback: () -> ()) -> (),
    --[[
        Marks a popup to open on the next frame.
        @param id string -- Popup id (must match BeginPopup).
        @param flags ImGuiPopupFlags? -- Optional popup flags.
    ]]
    OpenPopup: (id: string, flags: ImGuiPopupFlags?) -> (),
    --[[
        Pops the last id pushed with PushId.
    ]]
    PopId: () -> (),
    --[[
        Pops the last item width pushed with PushItemWidth.
    ]]
    PopItemWidth: () -> (),
    --[[
        Pops style colors pushed with PushStyleColor.
        @param count number? -- Number of colors to pop (default: 1).
    ]]
    PopStyleColor: (count: number?) -> (),
    --[[
        Pushes an id onto the id stack for unique widget ids.
        @param id string | number -- Id to push.
    ]]
    PushId: (id: string | number) -> (),
    --[[
        Pushes the width of subsequent items.
        @param item_width number -- Width in pixels (negative values align from the right).
    ]]
    PushItemWidth: (item_width: number) -> (),
    --[[
        Pushes a style color onto the stack.
        @param idx ImGuiCol | number -- Color style index.
        @param col Color3 -- Color to apply.
    ]]
    PushStyleColor: (idx: ImGuiCol | number, col: Color3) -> (),
    --[[
        Radio button. `active` is true when this option is selected.
        @param label string -- Radio label.
        @param active boolean -- Whether this radio is the active one.
        @return (boolean, boolean) -- Whether clicked, and the updated active state.
    ]]
    RadioButton: (label: string, active: boolean) -> (boolean, boolean),
    --[[
        Places the next widget on the same line as the previous one.
        @param offset number? -- Optional X offset from the line start.
        @param spacing number? -- Optional spacing from the previous widget.
    ]]
    SameLine: (offset: number?, spacing: number?) -> (),
    --[[
        Selectable text item.
        @param label string -- Item label.
        @param selected boolean -- Current selected state.
        @param flags ImGuiSelectableFlags? -- Optional selectable flags.
        @param size Vector2? -- Optional size.
        @return (boolean, boolean) -- Whether clicked, and the updated selected state.
    ]]
    Selectable: (label: string, selected: boolean, flags: ImGuiSelectableFlags?, size: Vector2?) -> (boolean, boolean),
    --[[
        Horizontal separator line.
    ]]
    Separator: () -> (),
    --[[
        Sets the cursor position in window coordinates.
        @param local_pos Vector2 -- New cursor position.
    ]]
    SetCursorPos: (local_pos: Vector2) -> (),
    --[[
        Allows the last item to overlap subsequent items (legacy overlap helper).
    ]]
    SetItemAllowOverlap: () -> (),
    --[[
        Makes the last item the default focused item when a window appears.
    ]]
    SetItemDefaultFocus: () -> (),
    --[[
        Focuses keyboard on the next widget, optionally offset into a multi-component widget.
        @param offset number? -- Component offset (default: 0).
    ]]
    SetKeyboardFocusHere: (offset: number?) -> (),
    --[[
        Sets the position of the next window.
        @param pos Vector2 -- Window position.
        @param cond ImGuiCond? -- When to apply the position.
        @param pivot Vector2? -- Pivot in 0–1 (0,0 = top-left).
    ]]
    SetNextWindowPos: (pos: Vector2, cond: ImGuiCond?, pivot: Vector2?) -> (),
    --[[
        Sets the size of the next window.
        @param size Vector2 -- Window size.
        @param cond ImGuiCond? -- When to apply the size.
    ]]
    SetNextWindowSize: (size: Vector2, cond: ImGuiCond?) -> (),
    --[[
        Sets min/max size constraints for the next window.
        @param min Vector2 -- Minimum size.
        @param max Vector2 -- Maximum size.
        @param custom_callback ((size: Vector2, min: Vector2, max: Vector2) -> Vector2)? -- Optional size callback.
        @param custom_callback_data any? -- Optional data forwarded to the callback.
    ]]
    SetNextWindowSizeConstraints: (min: Vector2, max: Vector2, custom_callback: ((size: Vector2, min: Vector2, max: Vector2) -> Vector2)?, custom_callback_data: any?) -> (),
    --[[
        Adjusts horizontal scroll so the current item is visible.
        @param center_x_ratio number? -- 0 = left, 0.5 = center, 1 = right.
    ]]
    SetScrollHereX: (center_x_ratio: number?) -> (),
    --[[
        Adjusts vertical scroll so the current item is visible.
        @param center_y_ratio number? -- 0 = top, 0.5 = center, 1 = bottom.
    ]]
    SetScrollHereY: (center_y_ratio: number?) -> (),
    --[[
        Angle slider in radians, displayed in degrees.
        @param label string -- Widget label.
        @param value number -- Current angle in radians.
        @param v_degrees_min number? -- Minimum degrees.
        @param v_degrees_max number? -- Maximum degrees.
        @param format string? -- Optional display format.
        @param flags number? -- Optional slider flags.
        @return (boolean, number) -- Whether the value changed, and the new angle in radians.
    ]]
    SliderAngle: (label: string, value: number, v_degrees_min: number?, v_degrees_max: number?, format: string?, flags: number?) -> (boolean, number),
    --[[
        Float slider.
        @param label string -- Widget label.
        @param value number -- Current value.
        @param min number -- Minimum value.
        @param max number -- Maximum value.
        @param format string? -- Optional display format.
        @param flags ImGuiSliderFlags? -- Optional slider flags.
        @return (boolean, number) -- Whether the value changed, and the new value.
    ]]
    SliderFloat: (label: string, value: number, min: number, max: number, format: string?, flags: ImGuiSliderFlags?) -> (boolean, number),
    --[[
        Integer slider.
        @param label string -- Widget label.
        @param value number -- Current value.
        @param min number -- Minimum value.
        @param max number -- Maximum value.
        @param format string? -- Optional display format.
        @param flags ImGuiSliderFlags? -- Optional slider flags.
        @return (boolean, number) -- Whether the value changed, and the new value.
    ]]
    SliderInt: (label: string, value: number, min: number, max: number, format: string?, flags: ImGuiSliderFlags?) -> (boolean, number),
    --[[
        Compact button using the current line height.
        @param label string -- Button label.
        @return boolean -- Whether the button was pressed.
    ]]
    SmallButton: (label: string) -> boolean,
    -- Constructor for ImGuiStringBuffer (`ImGui.StringBuffer.new()`).
    StringBuffer: ImGuiStringBufferConstructor,
    --[[
        Button that behaves like a tab item.
        @param label string -- Tab label.
        @param flags ImGuiTabItemFlags? -- Optional tab flags.
        @return boolean -- Whether the tab was selected.
    ]]
    TabItemButton: (label: string, flags: ImGuiTabItemFlags?) -> boolean,
    --[[
        Draws unformatted text.
        @param text string -- Text to display.
    ]]
    Text: (text: string) -> (),
    --[[
        Draws text in the given color.
        @param col Color3 -- Text color.
        @param text string -- Text to display.
    ]]
    TextColored: (col: Color3, text: string) -> (),
    --[[
        Draws text using the disabled text color.
        @param text string -- Text to display.
    ]]
    TextDisabled: (text: string) -> (),
    --[[
        Draws text with an optional end marker and flags.
        @param text string -- Text to display.
        @param text_end string? -- Optional end marker.
        @param flags number? -- Optional text flags.
    ]]
    TextEx: (text: string, text_end: string?, flags: number?) -> (),
    --[[
        Draws text wrapped to the current window width.
        @param text string -- Text to display.
    ]]
    TextWrapped: (text: string) -> (),
    --[[
        Pops a tree node started with TreeNode / TreeNodeEx.
    ]]
    TreePop: () -> (),
    --[[
        Tree node. Call TreePop if this returns true.
        @param label string -- Node label.
        @param flags ImGuiTreeNodeFlags? -- Optional tree flags.
        @return boolean -- Whether the node is open.
    ]]
    TreeNode: (label: string, flags: ImGuiTreeNodeFlags?) -> boolean,
    --[[
        Tree node with extra flags (same as TreeNode with flags).
        @param label string -- Node label.
        @param flags ImGuiTreeNodeFlags? -- Optional tree flags.
        @return boolean -- Whether the node is open.
    ]]
    TreeNodeEx: (label: string, flags: ImGuiTreeNodeFlags?) -> boolean,
    --[[
        Moves the cursor back to the left by indent_w (or the current indent spacing).
        @param indent_w number? -- Optional unindent width.
    ]]
    Unindent: (indent_w: number?) -> (),
}
declare ImGui: ImGui
--#endregion
