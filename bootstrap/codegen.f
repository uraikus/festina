// festina/codegen.py, ported to Festina -- the fourth and last stage.
//
// The other three ports needed a canonical dump invented for them.
// This one does not: codegen's output IS text, so the comparison is
// the LLVM IR itself, line for line (bootstrap/irdump.py). That makes
// it the strongest oracle in the project and the only one with no
// design decisions in it.
//
// It also makes the coverage number the most misleading, and the
// reason is measured rather than guessed: 382 of every module's lines
// are the identical runtime declaration block, which is 94% of the
// smallest file in the corpus. A port that could do nothing but print
// that block would already be within a couple of dozen lines of
// `benchmarks/hello.f`. So what counts here is file-specific lines
// reproduced, not files matched -- see bootstrap/irdiff.py's
// line_budget().
//
// Anything not yet ported emits an UNPORTED record and irdiff.py
// classifies the file as unported rather than as a match or a
// difference, the same rule astdiff.py and semdiff.py use. Coverage
// therefore only moves when something is really implemented.

// escape.f rather than semantic.f: it imports semantic.f itself, and
// codegen needs its answer before it can bind a single parameter
// (claude.md #74).
import escape.f

// ---------------------------------------------------------------------
// Output state.

arr[text] CG_IR = []
arr[text] CG_STRS = []
int CG_STR_N = 0

// String constants are INTERNED, not merely counted. codegen.py's
// `string_const` keys a dict on the literal's own text and names each
// one `@.str.<len(dict)>`, so a literal used twice is one global used
// twice. Counting instead would agree with the original on every
// program where no literal repeats -- which every file matching before
// this happened to be -- and then renumber every constant from the
// first repeat onward.
map[text] CG_STR_MAP = {}
bool CG_UNPORTED = false

// Whether the statement currently being walked has given up.
//
// CG_UNPORTED is sticky for the whole file -- it says "do not print
// this module" and never clears. This one clears before every
// statement, and it is what every "my subexpression failed, stop"
// guard reads.
//
// The distinction exists because collapsing the two made irdiff's
// blocker table a first-blocker histogram for the THIRD time. #291
// found it when cgUnported kept only the earliest reason; #292 found
// it again when early-return guards stopped the walk outright; and it
// survived both fixes at the expression level, because cgExpr returned
// immediately whenever CG_UNPORTED was already set -- so after one
// statement failed, no expression in the file was ever examined again.
// examples/ascii_scan.f reported `declaration of a non-scalar type` as
// its ONLY blocker while also needing method calls on every line of
// its loop.
//
// A per-statement flag gets both: the failing statement abandons its
// own walk (so no cascade of nonsense reasons from a subexpression
// that returned nothing), and the next statement starts clean.
bool CG_STUCK = false
text CG_WHY = ''
arr[text] CG_WHYS = []

// Output stops once something is unported, but the WALK does not: the
// module will not be printed either way, and continuing is what lets
// irdiff report every distinct blocker rather than only the first
// (decisions.md #291). Stopping the walk here is exactly the mistake
// that turned that table's two columns back into one.
void func cgEmit(line:text) {
    if CG_UNPORTED { return }
    CG_IR.push(line)
}

// EVERY distinct reason, not just the first.
//
// It used to keep only the earliest, which made irdiff's blocker table
// a histogram of FIRST blockers -- and that reads as a promise it
// cannot keep. Closing `StructDecl`, listed against 22 files, unlocked
// exactly zero of them: each one simply hit whatever was behind it.
// Collecting them all lets the table distinguish "blocked by this" from
// "blocked ONLY by this", and only the second number predicts what
// implementing something will actually buy.
void func cgUnported(what:text) {
    CG_UNPORTED = true
    CG_STUCK = true
    int i = 0
    while i < CG_WHYS.length {
        if CG_WHYS[i] == what { return }
        i++
    }
    CG_WHYS.push(what)
    if CG_WHY == '' { CG_WHY = what }
}

// ---------------------------------------------------------------------
// String constants.
//
// codegen.py emits `@.str.N = private unnamed_addr constant [L x i8]
// c"..."` where L is the BYTE length plus one for the terminator. A
// text's .length is code points, not bytes (specification.md 8.4), so
// a non-ASCII literal would compute the wrong L here. Rather than
// guess, a literal with any byte above 127 is reported unported --
// conservative in the one safe direction: a missing construct shows up
// as "not done yet" rather than as a silently wrong module.

// The C-string form of one BYTE, and the byte count it costs.
//
// The rule is per byte, not per character: a printable ASCII byte other
// than `"` and `\\` goes in literally, and every other byte -- control
// characters, and every byte of a multi-byte UTF-8 sequence -- goes in
// as `\\XX` with uppercase hex. Anything narrower than that diverges on
// the first literal that is not plain ASCII text.
text func cgCByte(b:int) {
    if b >= 32 && b < 127 && b != 34 && b != 92 { return b.toChar() }
    return `\\${cgHexN(b, 2)}`
}

// A text's bytes, escaped. Festina has no byte-level access to a
// `text` and no bitwise operators, so each code point is re-encoded to
// UTF-8 here arithmetically -- the shifts and masks spelled as
// divisions and remainders by powers of two.
text func cgCEscape(s:text) {
    text out = ''
    int i = 0
    while i < s.length {
        int c = s.charCodeAt(i)
        if c < 128 {
            out = out + cgCByte(c)
        } else if c < 2048 {
            out = out + cgCByte(192 + Math.floorDiv(c, 64))
            out = out + cgCByte(128 + c % 64)
        } else if c < 65536 {
            out = out + cgCByte(224 + Math.floorDiv(c, 4096))
            out = out + cgCByte(128 + Math.floorDiv(c, 64) % 64)
            out = out + cgCByte(128 + c % 64)
        } else {
            out = out + cgCByte(240 + Math.floorDiv(c, 262144))
            out = out + cgCByte(128 + Math.floorDiv(c, 4096) % 64)
            out = out + cgCByte(128 + Math.floorDiv(c, 64) % 64)
            out = out + cgCByte(128 + c % 64)
        }
        i++
    }
    return out
}

// The DECLARED length is a byte count, and `text.length` is a code
// point count -- so a literal with any multi-byte character would get
// an array too short for its own contents if this used `.length`.
int func cgUtf8Bytes(s:text) {
    int n = 0
    int i = 0
    while i < s.length {
        int c = s.charCodeAt(i)
        if c < 128 { n = n + 1 }
        else if c < 2048 { n = n + 2 }
        else if c < 65536 { n = n + 3 }
        else { n = n + 4 }
        i++
    }
    return n
}

text func cgStringConst(v:text) {
    if CG_STR_MAP[v] != null { return CG_STR_MAP[v] }
    text name = `@.str.${CG_STR_N}`
    CG_STR_N++
    CG_STR_MAP[v] = name
    int bytes = cgUtf8Bytes(v) + 1
    CG_STRS.push(`${name} = private unnamed_addr constant [${bytes} x i8] c"${cgCEscape(v)}\\00"`)
    return name
}

// ---------------------------------------------------------------------
// The runtime declaration block, verbatim.
//
// Identical in every module festina/codegen.py produces -- confirmed as
// the longest common prefix of all 83 compilable corpus files once each
// one's own source-path comment is set aside.

arr[text] CG_PRE = [
    '',
    'declare void @festina_runtime_init()',
    'declare void @festina_log_int(i64)',
    'declare void @festina_log_float(double)',
    'declare void @festina_log_bool(i8)',
    'declare i32 @_setjmp(ptr, ptr) returns_twice',
    'declare void @festina_try_push(ptr)',
    'declare void @festina_try_pop()',
    'declare ptr @festina_try_error()',
    'declare void @festina_cleanup_push(ptr, ptr)',
    'declare void @festina_cleanup_pop()',
    'declare void @festina_cleanup_pop_n(i64)',
    'declare void @festina_throw(ptr)',
    'declare void @festina_log_text(ptr)',
    'declare void @festina_fail(ptr)',
    'declare void @festina_troubleshoot(ptr, ptr)',
    'declare void @festina_fail_structured(ptr, ptr)',
    'declare ptr @festina_json_cursor_new(ptr)',
    'declare void @festina_json_cursor_free(ptr)',
    'declare void @festina_json_expect_end(ptr)',
    'declare void @festina_json_object_start(ptr)',
    'declare void @festina_json_array_start(ptr)',
    'declare i8 @festina_json_object_next(ptr, ptr)',
    'declare i8 @festina_json_array_next(ptr, ptr)',
    'declare ptr @festina_json_read_key(ptr)',
    'declare i8 @festina_json_key_matches(ptr, ptr)',
    'declare void @festina_json_skip_field_value(ptr)',
    'declare i64 @festina_json_read_int(ptr)',
    'declare double @festina_json_read_float(ptr)',
    'declare i8 @festina_json_read_bool(ptr)',
    'declare ptr @festina_json_read_text(ptr)',
    'declare ptr @festina_str_from_int(i64)',
    'declare ptr @festina_str_from_float(double)',
    'declare ptr @festina_str_from_bool(i8)',
    'declare ptr @festina_str_concat(ptr, ptr)',
    'declare i64 @festina_ascii_length(ptr)',
    'declare ptr @festina_ascii_alloc(i64)',
    'declare void @festina_ascii_release(ptr)',
    'declare ptr @festina_ascii_char_at(ptr, i64)',
    'declare ptr @festina_ascii_concat(ptr, ptr)',
    'declare i8 @festina_ascii_eq(ptr, ptr)',
    'declare ptr @festina_ascii_slice(ptr, i64, i64)',
    'declare ptr @festina_ascii_to_text(ptr)',
    'declare ptr @festina_ascii_from_text(ptr)',
    'declare ptr @festina_ascii_clone(ptr)',
    'declare ptr @festina_text_append(ptr, i64, ptr, i64, ptr)',
    'declare ptr @festina_text_own(ptr)',
    'declare double @acos(double)',
    'declare double @asin(double)',
    'declare double @atan(double)',
    'declare double @llvm.cos.f64(double)',
    'declare double @llvm.exp.f64(double)',
    'declare double @llvm.fabs.f64(double)',
    'declare double @llvm.log.f64(double)',
    'declare double @llvm.log10.f64(double)',
    'declare double @llvm.log2.f64(double)',
    'declare double @llvm.sin.f64(double)',
    'declare double @llvm.sqrt.f64(double)',
    'declare double @tan(double)',
    'declare double @atan2(double, double)',
    'declare double @llvm.maxnum.f64(double, double)',
    'declare double @llvm.minnum.f64(double, double)',
    'declare double @llvm.pow.f64(double, double)',
    'declare double @festina_random()',
    'declare ptr @festina_blob_open(ptr)',
    'declare ptr @festina_blob_load_dispatch(ptr, ptr)',
    'declare void @festina_register_async_io_hooks()',
    'declare ptr @festina_thread_register(ptr, ptr, ptr, ptr, ptr)',
    'declare void @festina_thread_spawn(ptr)',
    'declare ptr @festina_thread_get_main_handle()',
    'declare i8 @festina_thread_is_main(ptr)',
    'declare void @festina_thread_post(ptr, ptr, ptr, i64)',
    'declare ptr @festina_thread_pool_select(ptr, i64, i64)',
    'declare void @festina_thread_post_outbound(ptr, ptr, i64)',
    'declare i64 @festina_thread_alloc_txn_id()',
    'declare void @festina_thread_register_callback(ptr, i64, ptr, ptr, i8)',
    'declare void @festina_thread_reply(ptr, ptr, ptr, ptr)',
    'declare void @festina_set_global_message_handler(ptr)',
    'declare void @festina_thread_set_db_close(ptr, ptr)',
    'declare void @festina_thread_db_close(ptr)',
    'declare void @festina_thread_set_http_context(ptr, ptr, ptr, ptr)',
    'declare void @festina_thread_http_service_pass(i32)',
    'declare void @festina_thread_http_teardown()',
    'declare ptr @festina_conn_detach(ptr)',
    'declare void @festina_thread_give_request(ptr, ptr, ptr)',
    'declare void @festina_thread_deliver_given_request(ptr)',
    'declare void @festina_thread_kill(ptr)',
    'declare void @festina_thread_wait_drained(ptr)',
    'declare void @festina_thread_live(ptr, ptr)',
    'declare i8 @festina_thread_is_alive(ptr)',
    'declare void @festina_register_thread_hooks()',
    'declare ptr @festina_blob_clone(ptr)',
    'declare ptr @festina_image_clone(ptr)',
    'declare ptr @festina_audio_clone(ptr)',
    'declare ptr @festina_url_clone(ptr)',
    'declare void @festina_noop_release(ptr)',
    'declare ptr @festina_blob_from_bytes(ptr, i64)',
    'declare void @festina_blob_release(ptr)',
    'declare ptr @festina_blob_to_text(ptr)',
    'declare ptr @festina_blob_bytes(ptr, ptr)',
    'declare i64 @festina_blob_length(ptr)',
    'declare i64 @festina_blob_byte_at(ptr, i64)',
    'declare ptr @festina_blob_slice(ptr, i64, i64)',
    'declare i8 @festina_blob_write(ptr, ptr)',
    'declare i8 @festina_blob_append(ptr, ptr)',
    'declare i8 @festina_blob_exists(ptr)',
    'declare i8 @festina_blob_delete(ptr)',
    'declare i8 @festina_blob_save(ptr, ptr)',
    'declare i8 @festina_blob_save_copy(ptr, ptr)',
    'declare i8 @festina_map_delete(ptr, ptr, i64, ptr, ptr, ptr)',
    'declare void @festina_regex_mark_cached(ptr)',
    'declare ptr @festina_read_file(ptr)',
    'declare i8 @festina_write_file(ptr, ptr)',
    'declare i8 @festina_append_file(ptr, ptr)',
    'declare i8 @festina_file_exists(ptr)',
    'declare i8 @festina_delete_file(ptr)',
    'declare i64 @festina_now_ms()',
    'declare ptr @festina_format_time(i64, ptr)',
    'declare i8 @festina_mkdir(ptr)',
    'declare ptr @festina_ls(ptr)',
    'declare i8 @festina_str_eq(ptr, ptr)',
    'declare i64 @festina_text_to_int(ptr)',
    'declare ptr @festina_text_slice(ptr, i64, i64)',
    'declare i64 @festina_text_index_of(ptr, ptr, i64)',
    'declare i8 @festina_text_starts_with(ptr, ptr)',
    'declare i8 @festina_text_ends_with(ptr, ptr)',
    'declare ptr @festina_text_to_lower(ptr)',
    'declare ptr @festina_text_to_upper(ptr)',
    'declare ptr @festina_text_repeat(ptr, i64)',
    'declare double @festina_text_to_float(ptr)',
    'declare ptr @festina_text_trim(ptr)',
    'declare ptr @festina_text_char_at(ptr, i64)',
    'declare i64 @festina_text_char_code_at(ptr, i64)',
    'declare ptr @festina_int_to_char(i64)',
    'declare i64 @festina_text_length(ptr)',
    'declare ptr @festina_argv_array(i32, ptr)',
    'declare i64 @festina_process_exec(ptr)',
    'declare i64 @strlen(ptr)',
    'declare void @festina_open_port(i64)',
    'declare void @festina_close_port(i64)',
    'declare void @festina_open_secure_port(i64, ptr, i64)',
    'declare void @festina_register_tls_hooks()',
    'declare ptr @festina_parse_url(ptr)',
    'declare ptr @festina_url_protocol(ptr)',
    'declare ptr @festina_url_username(ptr)',
    'declare ptr @festina_url_password(ptr)',
    'declare ptr @festina_url_hostname(ptr)',
    'declare i64 @festina_url_port(ptr)',
    'declare ptr @festina_url_pathname(ptr)',
    'declare ptr @festina_url_hash(ptr)',
    'declare ptr @festina_url_search_params(ptr)',
    'declare void @festina_release_url(ptr)',
    'declare void @festina_register_request_handler(ptr)',
    'declare void @festina_register_upgrade_handler(ptr)',
    'declare void @festina_register_message_handler(ptr)',
    'declare void @festina_register_socketclose_handler(ptr)',
    'declare void @festina_run_http_loop()',
    'declare void @festina_register_http_service_hooks()',
    'declare ptr @festina_http_literal_new(ptr, ptr, i64, ptr, ptr, i64, ptr)',
    'declare ptr @festina_http_url(ptr)',
    'declare ptr @festina_http_method(ptr)',
    'declare i64 @festina_http_code(ptr)',
    'declare ptr @festina_http_headers(ptr)',
    'declare ptr @festina_http_callback(ptr)',
    'declare void @festina_http_ok(ptr)',
    'declare void @festina_http_redirect(ptr, ptr)',
    'declare void @festina_http_upgrade(ptr)',
    'declare ptr @festina_http_to_blob(ptr)',
    'declare ptr @festina_http_to_img(ptr)',
    'declare ptr @festina_http_to_aud(ptr)',
    'declare ptr @festina_http_to_text(ptr)',
    'declare void @festina_http_send(ptr, ptr)',
    'declare void @festina_http_send_client_dispatch(ptr)',
    'declare void @festina_release_http(ptr)',
    'declare ptr @festina_socket_state(ptr)',
    'declare void @festina_socket_send_text(ptr, ptr)',
    'declare void @festina_socket_send_binary(ptr, ptr, i64)',
    'declare void @festina_socket_close(ptr)',
    'declare void @festina_release_conn_handle(ptr)',
    'declare ptr @festina_db_open(ptr)',
    'declare void @festina_sync_table(ptr, ptr, ptr, ptr, i32)',
    'declare void @festina_db_close(ptr)',
    'declare ptr @festina_sqlite_prepare(ptr, ptr)',
    'declare ptr @festina_sqlite_prepare_cached(ptr, ptr, ptr)',
    'declare ptr @festina_sb_new()',
    'declare void @festina_sb_append(ptr, ptr)',
    'declare void @festina_sb_append_n(ptr, ptr, i64)',
    'declare void @festina_sb_append_json_text(ptr, ptr)',
    'declare void @festina_sb_append_json_int(ptr, i64)',
    'declare void @festina_sb_append_json_float(ptr, double)',
    'declare void @festina_sb_append_json_bool(ptr, i8)',
    'declare void @festina_sb_append_json_bool64(ptr, i64)',
    'declare void @festina_sb_append_handle(ptr, ptr, ptr)',
    'declare ptr @festina_sb_finish(ptr)',
    'declare ptr @festina_text_split(ptr, ptr)',
    'declare ptr @festina_regex_split(ptr, ptr)',
    'declare ptr @festina_arr_join(ptr, ptr, ptr)',
    'declare void @festina_sqlite_bind_int(ptr, i32, i64)',
    'declare void @festina_sqlite_bind_float(ptr, i32, double)',
    'declare void @festina_sqlite_bind_text(ptr, i32, ptr)',
    'declare void @festina_sqlite_bind_null(ptr, i32)',
    'declare void @festina_sqlite_bind_blob(ptr, i32, ptr, i64)',
    'declare void @festina_set_audio_decoder(ptr)',
    'declare void @festina_set_image_decoder(ptr)',
    'declare ptr @festina_audio_bytes(ptr, ptr)',
    'declare ptr @festina_image_bytes(ptr, ptr)',
    'declare ptr @festina_audio_from_bytes(ptr, i64, ptr)',
    'declare void @festina_audio_free(ptr)',
    'declare ptr @festina_image_from_bytes(ptr, i64, ptr)',
    'declare void @festina_sqlite_exec(ptr)',
    'declare void @festina_sqlite_collect_rows(ptr, i32, ptr, ptr, ptr, ptr, i8)',
    'declare i8 @festina_row_undefined(ptr, ptr, i32, ptr)',
    'declare ptr @festina_regex_compile(ptr, ptr)',
    'declare ptr @festina_regex_compile_memo(ptr, ptr, ptr)',
    'declare void @festina_regex_free(ptr)',
    'declare i8 @festina_regex_test(ptr, ptr)',
    'declare ptr @festina_regex_match(ptr, ptr)',
    'declare ptr @festina_str_replace(ptr, ptr, ptr)',
    'declare ptr @festina_regex_replace(ptr, ptr, ptr)',
    'declare void @festina_graphics_init()',
    'declare void @festina_run_event_loop()',
    'declare void @festina_draw_rect(i64, i64, i64, i64)',
    'declare void @festina_draw_rect_color(i64, i64, i64, i64, i64)',
    'declare void @festina_draw_rect_colors(i64, i64, i64, i64, i64, i64)',
    'declare void @festina_draw_pixel(i64, i64)',
    'declare void @festina_draw_pixel_color(i64, i64, i64)',
    'declare void @festina_draw_circle(i64, i64, i64)',
    'declare void @festina_draw_circle_color(i64, i64, i64, i64)',
    'declare void @festina_draw_circle_colors(i64, i64, i64, i64, i64)',
    'declare void @festina_draw_text(ptr, i64, i64)',
    'declare void @festina_set_fill_rgb(i64, i64, i64)',
    'declare void @festina_set_border_rgb(i64, i64, i64)',
    'declare void @festina_set_fill_color(i64)',
    'declare void @festina_set_border_color(i64)',
    'declare void @festina_set_font_value(ptr)',
    'declare void @festina_set_line_width(i64)',
    'declare void @festina_set_font(i64, ptr, ptr)',
    'declare i64 @festina_measure_text_width(ptr)',
    'declare i64 @festina_measure_text_height(ptr)',
    'declare ptr @festina_load_image(ptr)',
    'declare ptr @festina_load_image_via(ptr, ptr)',
    'declare ptr @festinaDecodeImage(ptr)',
    'declare ptr @festina_image_load_dispatch(ptr, ptr)',
    'declare i8 @festina_save_canvas(ptr)',
    'declare ptr @festina_canvas_to_image()',
    'declare void @festina_render()',
    'declare void @festina_clear_canvas()',
    'declare void @festina_clear_rect(i64, i64, i64, i64)',
    'declare void @festina_clear_circle(i64, i64, i64)',
    'declare void @festina_clear_pixel(i64, i64)',
    'declare void @festina_set_alpha(double)',
    'declare void @festina_fill_linear_gradient(i64, i64, i64, i64, i64, i64)',
    'declare void @festina_fill_radial_gradient(i64, i64, i64, i64, i64)',
    'declare void @festina_translate(i64, i64)',
    'declare void @festina_rotate(double)',
    'declare void @festina_scale(double, double)',
    'declare void @festina_reset_transform()',
    'declare void @festina_save_state()',
    'declare void @festina_restore_state()',
    'declare void @festina_begin_path()',
    'declare void @festina_move_to(i64, i64)',
    'declare void @festina_line_to(i64, i64)',
    'declare void @festina_curve_to(i64, i64, i64, i64, i64, i64)',
    'declare void @festina_close_path()',
    'declare void @festina_fill_path()',
    'declare void @festina_stroke_path()',
    'declare i64 @festina_image_width(ptr)',
    'declare i64 @festina_image_height(ptr)',
    'declare ptr @festina_image_clip(ptr, i64, i64, i64, i64)',
    'declare ptr @festina_blank_image(i64, i64)',
    'declare ptr @festina_image_from_pixels(ptr, i64, i64)',
    'declare ptr @festina_image_to_pixels(ptr)',
    'declare i64 @festina_get_pixel_color(i64, i64)',
    'declare i64 @festina_image_get_pixel_color(ptr, i64, i64)',
    'declare void @festina_image_resize(ptr, i64, i64)',
    'declare void @festina_image_draw_rect(ptr, i64, i64, i64, i64)',
    'declare void @festina_image_draw_rect_color(ptr, i64, i64, i64, i64, i64)',
    'declare void @festina_image_draw_rect_colors(ptr, i64, i64, i64, i64, i64, i64)',
    'declare void @festina_image_draw_pixel(ptr, i64, i64)',
    'declare void @festina_image_draw_pixel_color(ptr, i64, i64, i64)',
    'declare void @festina_image_draw_circle(ptr, i64, i64, i64)',
    'declare void @festina_image_draw_circle_color(ptr, i64, i64, i64, i64)',
    'declare void @festina_image_draw_circle_colors(ptr, i64, i64, i64, i64, i64)',
    'declare void @festina_image_draw_text(ptr, ptr, i64, i64)',
    'declare void @festina_image_translate(ptr, i64, i64)',
    'declare void @festina_image_rotate(ptr, double)',
    'declare void @festina_image_scale(ptr, double, double)',
    'declare void @festina_image_reset_transform(ptr)',
    'declare void @festina_image_save_state(ptr)',
    'declare void @festina_image_restore_state(ptr)',
    'declare void @festina_image_clear(ptr)',
    'declare void @festina_image_clear_rect(ptr, i64, i64, i64, i64)',
    'declare void @festina_image_clear_circle(ptr, i64, i64, i64)',
    'declare void @festina_image_clear_pixel(ptr, i64, i64)',
    'declare void @festina_image_blend_row(ptr, i64, i64, i64, ptr, i64, i64, i64, double)',
    'declare void @festina_image_blend_row_words(ptr, i64, i64, i64, ptr, ptr)',
    'declare void @festina_image_clear_row(ptr, i64, i64, i64, ptr)',
    'declare void @festina_image_draw_image(ptr, ptr, i64, i64)',
    'declare void @festina_image_draw_image_scaled(ptr, ptr, i64, i64, i64, i64)',
    'declare void @festina_image_free(ptr)',
    'declare i8 @festina_image_save(ptr, ptr)',
    'declare i8 @festina_image_save_copy(ptr, ptr)',
    'declare void @festina_draw_image(ptr, i64, i64)',
    'declare void @festina_draw_image_scaled(ptr, i64, i64, i64, i64)',
    'declare void @festina_draw_image_region(ptr, i64, i64, i64, i64, i64, i64, i64, i64)',
    'declare void @festina_register_mouse_down_handler(ptr)',
    'declare void @festina_register_mouse_up_handler(ptr)',
    'declare void @festina_register_mouse_handler(ptr)',
    'declare void @festina_register_mouse_wheel_up_handler(ptr)',
    'declare void @festina_register_mouse_wheel_down_handler(ptr)',
    'declare void @festina_register_key_down_handler(ptr)',
    'declare void @festina_register_key_up_handler(ptr)',
    'declare void @festina_register_resize_handler(ptr)',
    'declare void @festina_register_close_handler(ptr)',
    'declare void @festina_register_exit_handler(ptr)',
    'declare void @festina_program_exit(i64)',
    'declare void @festina_install_shutdown_handler()',
    'declare i64 @festina_client_width()',
    'declare i64 @festina_client_height()',
    'declare i64 @festina_screen_width()',
    'declare i64 @festina_screen_height()',
    'declare double @festina_device_pixel_ratio()',
    'declare void @festina_set_client_width(i64)',
    'declare void @festina_set_client_height(i64)',
    'declare void @festina_enter_fullscreen()',
    'declare void @festina_exit_fullscreen()',
    'declare void @festina_show_cursor()',
    'declare void @festina_hide_cursor()',
    'declare i64 @festina_set_timeout(ptr, i64)',
    'declare i64 @festina_set_interval(ptr, i64)',
    'declare void @festina_clear_timeout(i64)',
    'declare void @festina_clear_interval(i64)',
    'declare void @festina_run_timer_loop()',
    'declare ptr @festina_load_audio(ptr)',
    'declare ptr @festina_audio_load_dispatch(ptr, ptr)',
    'declare i64 @festina_audio_play_on(ptr, i64, i8, i8)',
    'declare void @festina_audio_stop_clip(ptr)',
    'declare i8 @festina_audio_save(ptr, ptr)',
    'declare i8 @festina_audio_save_copy(ptr, ptr)',
    'declare void @festina_stop_audio_player(i64)',
    'declare i8 @festina_audio_is_playing(ptr)',
    'declare i8 @festina_channel_is_playing(i64)',
    'declare void @festina_set_max_audio_players(i64)',
    'declare i64 @festina_get_max_audio_players()',
    'declare ptr @malloc(i64)',
    'declare ptr @calloc(i64, i64)',
    'declare void @free(ptr)',
    'declare void @festina_clear_text(ptr)',
    'declare void @festina_begin_clearing()',
    'declare void @festina_end_clearing()',
    'declare void @festina_free_z(ptr)',
    'declare void @festina_retain(ptr)',
    'declare void @festina_release(ptr)',
    'declare void @festina_cycle_add_root(ptr, ptr, ptr, ptr)',
    'declare void @festina_cycle_flush()',
    'declare void @festina_cycle_defer_free(ptr)',
    'declare i8 @festina_cycle_begin_gray(ptr)',
    'declare void @festina_cycle_dec(ptr)',
    'declare void @festina_cycle_inc(ptr)',
    'declare i64 @festina_cycle_begin_scan(ptr)',
    'declare void @festina_cycle_set_black(ptr)',
    'declare i8 @festina_cycle_needs_black(ptr)',
    'declare i8 @festina_cycle_begin_white(ptr)',
    'declare void @festina_cycle_visit_array(ptr, ptr)',
    'declare void @festina_cycle_visit_map(ptr, ptr)',
    'declare void @festina_cycle_dispose_array(ptr)',
    'declare void @festina_cycle_dispose_map(ptr)',
    'declare i8 @festina_release_check(ptr)',
    'declare void @festina_release_array(ptr)',
    'declare void @festina_array_push(ptr, ptr, i64, ptr)',
    'declare void @festina_array_unshift(ptr, ptr, i64, ptr)',
    'declare i8 @festina_array_pop(ptr, ptr, i64, ptr)',
    'declare i8 @festina_array_shift(ptr, ptr, i64, ptr)',
    'declare void @festina_array_splice(ptr, ptr, i64, i64, i64, ptr)',
    'declare void @festina_array_splice_insert(ptr, ptr, i64, i64, i64, ptr, i64, ptr)',
    'declare i64 @festina_array_index_of(ptr, i64, ptr, i8)',
    'declare void @festina_array_sort(ptr, i64, ptr, ptr)',
    'declare void @festina_release_map(ptr)',
    'declare ptr @festina_getenv(ptr)',
    'declare void @festina_map_set(ptr, ptr, ptr, ptr, ptr, i64)',
    'declare i64 @festina_map_get(ptr, i64, ptr, i64)',
    'declare void @festina_map_for_each(ptr, i64, ptr)',
    'declare void @festina_map_keys(ptr, i64, ptr)',
    'declare void @festina_map_values(ptr, i64, i64, i8, i8, ptr)',
    'declare void @festina_map_free_entries(ptr, i64)',
    'declare void @festina_map_clone(ptr, i64, ptr, ptr, ptr, ptr, ptr)',
    'declare i64 @llvm.fptosi.sat.i64.f64(double)',
    'declare double @llvm.floor.f64(double)',
    'declare double @llvm.ceil.f64(double)',
    'declare double @llvm.round.f64(double)',
    'declare double @llvm.trunc.f64(double)',
    '',
    '@__festina_db = global ptr null',
    '',
    '%struct._FestinaArray = type { i64, ptr }',
    '%struct._FestinaAmorArray = type { i64, ptr, i64 }',
    '%struct._FestinaMap = type { i64, ptr, i64, i64 }',
    '%struct._FestinaFont = type { i64, i64, i64, ptr }',
    '%struct._FestinaEnumBox = type { ptr, i64 }'
]

// ---------------------------------------------------------------------
// Numeric literals.
//
// Two conversions LLVM needs and Festina has no primitive for. Neither
// required a language change; both are exact-or-unported, never
// approximate, which is the same rule semantic.f's inferExpr follows:
// a partial implementation inside a differential test has to be wrong
// in one direction only.

text HEXD = '0123456789ABCDEF'

text func cgHexN(value:int, digits:int) {
    text out = ''
    int v = value
    int i = 0
    while i < digits {
        int d = v % 16
        out = HEXD.charCodeAt(d).toChar() + out
        // Math.floorDiv, not `/`: `/` always answers float (claude.md
        // #61), so plain division here would turn the running value
        // into a double and lose the low bits of a 52-bit mantissa.
        v = Math.floorDiv(v, 16)
        i++
    }
    return out
}

// A decimal literal's text to the double it denotes, by the classic
// exact fast path: all the digits as an integer, divided by a power of
// ten. Both operands are exactly representable while the digits fit in
// 2^53 and the scale in 10^22, and IEEE division is correctly rounded,
// so the result is the correctly-rounded double -- verified against
// Python's own strtod over 50,000 generated literals with no
// mismatch. Outside that window it refuses rather than approximating;
// a real strtod is what a literal like 0.30000000000000004 needs.
bool CG_NUM_OK = true

// Festina's `text` has no `.slice()`, so dropping the last character
// is a rebuild. Only ever called on a digit string, so a code-point
// walk is a byte walk here.
text func cgDropLast(s:text) {
    text out = ''
    int i = 0
    while i < s.length - 1 {
        out = out + s.charCodeAt(i).toChar()
        i++
    }
    return out
}

float func cgParseFloat(s:text) {
    CG_NUM_OK = true
    arr[text] parts = s.split('.')
    if parts.length == 1 {
        if parts[0].length > 18 { CG_NUM_OK = false  return 0.0 }
        return parts[0].toInt().toFloat()
    }
    if parts.length != 2 { CG_NUM_OK = false  return 0.0 }
    // Trailing zeros in the FRACTION are stripped first, and that is
    // exact rather than approximate: dropping one divides both the
    // digit integer and the power of ten by the same 10, so the
    // quotient is unchanged. Without it the window is decided by the
    // SPELLING rather than the value, and `4503599627370496.0` -- 2^52,
    // exactly representable -- is refused for a zero that carries no
    // information. That literal is in this port's own source, so the
    // difference is between self-hosting and not.
    text frac = parts[1]
    while frac.length > 0 {
        if frac.charCodeAt(frac.length - 1) != 48 { break }
        frac = cgDropLast(frac)
    }
    int k = frac.length
    if k > 22 { CG_NUM_OK = false  return 0.0 }
    text digits = parts[0] + frac
    if digits.length > 18 { CG_NUM_OK = false  return 0.0 }
    int d = digits.toInt()
    if d >= 9007199254740992 { CG_NUM_OK = false  return 0.0 }
    float p = 1.0
    int i = 0
    while i < k {
        p = p * 10.0
        i++
    }
    return d.toFloat() / p
}

// The IEEE-754 bit pattern, as LLVM's `0x` double form wants it.
//
// Festina has no bitwise operators and no float-bit access, so the
// fields are recovered by arithmetic: normalize into [1, 2) counting
// the exponent, then scale the mantissa by 2^52. The sign and exponent
// are printed as three hex digits and the mantissa as thirteen, rather
// than assembled into one integer, because setting bit 63 would
// overflow a signed i64.
//
// Verified against Python's struct.pack over 60,000 values: exact
// everywhere except subnormals, which the normalize loop cannot reach
// and which are refused here. Negative zero would also be wrong (it
// compares equal to zero), but it is unreachable: Festina has no
// negative literal -- unary minus is a separate operator, which
// festina/codegen.py emits as a runtime negation rather than folding
// into a constant -- so _format_double never sees one.
text func cgDoubleHex(v:float) {
    if v == 0.0 { return '0x0000000000000000' }
    int sign = 0
    float av = v
    if v < 0.0 {
        sign = 1
        av = 0.0 - v
    }
    int e = 0
    while av >= 2.0 {
        av = av / 2.0
        e++
    }
    while av < 1.0 {
        av = av * 2.0
        e = e - 1
    }
    if e < 0 - 1022 {
        cgUnported('subnormal float literal')
        return '0x0000000000000000'
    }
    int frac = Math.round((av - 1.0) * 4503599627370496.0)
    return `0x${cgHexN(sign * 2048 + e + 1023, 3)}${cgHexN(frac, 13)}`
}

// ---------------------------------------------------------------------
// Scalar globals.
//
// A top-level declaration is a global. int/float/bool only for now:
// `text` needs three globals and an own-then-free dance at every
// assignment, and every other type needs a header allocation, so both
// report unported rather than being half-emitted.

text func cgLlvmType(t:Ty) {
    if t == null { return '' }
    if t.kind != 'prim' { return '' }
    if t.name == 'int' { return 'i64' }
    if t.name == 'float' { return 'double' }
    if t.name == 'bool' { return 'i8' }
    return ''
}

// The LLVM type of a STRUCT FIELD, which unlike cgLlvmType always has
// an answer: every type that is not int/float/bool/color is passed as a
// pointer to its own storage.
//
// `color` is the trap. It is the only type outside the int/float/bool
// primitives that does NOT lower to `ptr` -- a packed RGBA value living
// in an i64 -- so treating "not a scalar primitive" as "pointer" gets
// every struct with a color field silently wrong in its layout.
text func cgFieldType(t:Ty) {
    if t == null { return 'ptr' }
    if t.kind == 'prim' {
        if t.name == 'int' { return 'i64' }
        if t.name == 'float' { return 'double' }
        if t.name == 'bool' { return 'i8' }
        if t.name == 'color' { return 'i64' }
    }
    return 'ptr'
}

text func cgZeroFor(ty:text) {
    if ty == 'double' { return '0.0' }
    if ty == 'ptr' { return 'null' }
    return '0'
}

// The constant a store writes, or '' when the initializer is not one
// this slice understands.
text func cgConstFor(ty:text, init:Node) {
    if init.kind == 'NumberLit' {
        text raw = fieldOf(init, 'value').raw
        if ty == 'double' {
            float f = cgParseFloat(raw)
            if CG_NUM_OK == false {
                cgUnported('float literal outside the exact-conversion window')
                return ''
            }
            return cgDoubleHex(f)
        }
        if raw.length > 18 {
            cgUnported('integer literal too long to convert')
            return ''
        }
        return `${raw.toInt()}`
    }
    if init.kind == 'BoolLit' {
        if fieldOf(init, 'value').raw == 'true' { return '1' }
        return '0'
    }
    cgUnported(`initializer ${init.kind}`)
    return ''
}
// ---------------------------------------------------------------------
// Name generators.
//
// Three separate counters, all module-wide, because that is what
// festina/codegen.py has: `tmp_counter` and `label_counter` are
// instance state and `_uid` is a CLASS attribute (decisions.md #289).
// A port that made any of them per-function would produce structurally
// identical IR with every generated name shifted, which reads as a
// difference on every line rather than as one wrong decision.

int CG_TMP = 0
int CG_LABEL = 0
int CG_UID = 0

text func cgTmp() {
    CG_TMP++
    return `%t${CG_TMP}`
}

text func cgLabel(prefix:text) {
    CG_LABEL++
    return `${prefix}${CG_LABEL}`
}

int func cgUid() {
    CG_UID++
    return CG_UID
}

// ---------------------------------------------------------------------
// Values.
//
// An emitted expression is an LLVM operand plus both of its types: the
// LLVM one to spell instructions with, and the Festina one to decide
// things LLVM cannot see -- which `log` overload to call, whether a
// comparison is signed-integer or floating-point, whether a mix needs
// an sitofp. `fty` is '' for anything not yet understood.

struct Val {
    v:text
    lty:text
    fty:text
    sname:text
    // An `arr[T]` value's own element field-type. Needed the moment
    // indexing exists: the header is the same shape whatever T is, so
    // the element type is not recoverable from the value itself and has
    // to travel with it.
    ety:text
    // Whether a COERCION just minted this value, so it already owns a
    // reference nothing else holds. Normally the source expression
    // answers that -- see cgIsOwningRefcountedSource -- and the two
    // disagree only where a coercion turns a borrowed value into a
    // fresh one.
    fresh:bool
    // claude.md #174: whether an `arr[T]` value is an AMORTIZED one.
    // The two are byte-compatible in their first two fields, so every
    // read -- indexing, `.length`, iteration, the release cascade --
    // works on either unchanged. Only the five operations that can grow
    // the buffer need to know, and only the value can tell them: the
    // header looks identical from the pointer alone.
    //
    // Spelled `isAmor` because `amor` is a keyword.
    isAmor:bool
    // claude.md #332: whether this is a pointer TO a `weak` field's
    // slot. Travels on the Val because cgFieldPtr is the only place
    // that knows the owner's name, and the load, the store and the
    // release cascade all need the answer afterwards.
    isWeak:bool
}

Val func cgVal(v:text, lty:text, fty:text) {
    Val r
    r.v = v
    r.lty = lty
    r.fty = fty
    return r
}

// A struct-typed value has to carry WHICH struct, or a field access
// through it has no layout to GEP against.
Val func cgArrVal(v:text, ety:text) {
    Val r
    r.v = v
    r.lty = 'ptr'
    r.fty = 'arr'
    r.ety = ety
    return r
}

// claude.md #141: a first-class function value. The `ety` slot carries
// the encoded SIGNATURE, for the same reason a container's carries its
// element type -- an indirect call has to spell every argument's LLVM
// type and the pointer itself says nothing about them.
Val func cgFuncVal(v:text, sig:text) {
    Val r
    r.v = v
    r.lty = 'ptr'
    r.fty = 'func'
    r.ety = sig
    return r
}

// The same for a map: its value type is no more recoverable from the
// header than an array's element type is.
Val func cgMapVal(v:text, ety:text) {
    Val r
    r.v = v
    r.lty = 'ptr'
    r.fty = 'map'
    r.ety = ety
    return r
}

// A sqlite result ROW. Deliberately not a struct Val with a different
// name: a row is not laid out the way a struct is -- flat 8-byte slots
// with no LLVM type of its own -- so every place that reaches for
// %struct.<name> has to miss it. The table name rides in `sname`
// because that is the one slot a value's own type name has, and
// TBL_COLS is what tells a table name from a struct one.
Val func cgTableVal(v:text, tname:text) {
    Val r
    r.v = v
    r.lty = 'ptr'
    r.fty = 'table'
    r.sname = tname
    return r
}

Val func cgStructVal(v:text, sname:text) {
    Val r
    r.v = v
    r.lty = 'ptr'
    r.fty = 'struct'
    r.sname = sname
    return r
}

text func cgLtyOf(fty:text) {
    if fty == 'int' { return 'i64' }
    // claude.md #91: a colour is a PACKED 0xRRGGBB integer, so it costs
    // one register and comparing two is one integer compare.
    if fty == 'color' { return 'i64' }
    if fty == 'float' { return 'double' }
    if fty == 'blob' { return 'ptr' }
    if fty == 'bool' { return 'i8' }
    if fty == 'text' { return 'ptr' }
    // arr[T], map[T] and struct values are all a pointer to their own
    // storage -- never the aggregate inline (claude.md #79), which is
    // what gives two bindings a shared identity on assignment.
    if fty == 'arr' { return 'ptr' }
    if fty == 'map' { return 'ptr' }
    if fty == 'struct' { return 'ptr' }
    // A row is one pointer too, to storage the RUNTIME laid out rather
    // than codegen -- which is why it has no payload type of its own.
    if fty == 'table' { return 'ptr' }
    // claude.md #141: a first-class function value is a bare LLVM
    // function pointer. It is never allocated and never freed -- a
    // declared function is immortal for the process's lifetime -- so
    // it rides every generic SCALAR-shaped path (declaration, struct
    // field, array element, map value, argument passing) unchanged,
    // with no refcount, no tracking and no release.
    if fty == 'func' { return 'ptr' }
    // A regex is a handle, like a blob: one pointer, no payload of its
    // own that codegen lays out.
    if fty == 'regex' { return 'ptr' }
    // claude.md #256: an ascii is one pointer too, but unlike text it
    // is REFCOUNTED -- the pointer handed around is the payload, with
    // a {length, refcount} header sitting 16 bytes before it.
    if fty == 'ascii' { return 'ptr' }
    // claude.md #118: img and aud are handles carrying the same
    // refcount header a blob does -- one pointer, no payload codegen
    // lays out.
    if fty == 'img' { return 'ptr' }
    if fty == 'aud' { return 'ptr' }
    // claude.md #91: a font is a pointer to a STATIC record in
    // read-only data. Nothing allocates or frees one, so unlike every
    // other pointer-shaped type it is never retained or released.
    if fty == 'font' { return 'ptr' }
    // claude.md #195/#216: a `thread` value is one opaque pointer to a
    // FestinaThreadHandle the runtime owns for the process's lifetime.
    // Nothing ever allocates, retains or releases one here, so it sits
    // beside `font` rather than with the refcounted handles.
    if fty == 'thread' { return 'ptr' }
    // claude.md #151/#162: a request, a websocket connection and a
    // parsed URL are each one pointer to a runtime-owned value. The
    // first two are HANDLES onto a connection the connection table
    // owns separately; the third owns its own component buffers.
    if fty == 'http' { return 'ptr' }
    if fty == 'socket' { return 'ptr' }
    if fty == 'url' { return 'ptr' }
    // claude.md #176: an enum value is one pointer either way -- to the
    // member struct it currently holds, or to its own {tag, value} box.
    if fty == 'enum' { return 'ptr' }
    return ''
}

// A function type flattened to text, because the port keys everything
// on strings and a `func[int,int]:int` has to survive in the one
// element-type slot a binding gets. Each parameter is `fty:key` -- the
// key carrying a struct's name or a container's element type, empty
// for a scalar -- parameters joined by `;`, and the return type after
// a `|`. A void return is spelled `void:`.
//
// Parseable with `.split()` alone, which is the constraint: Festina's
// `text` has no `.slice()`, so an encoding that needed index
// arithmetic to decode would need a character walk instead.
text func cgTyKeyOf(t:Ty) {
    if t == null { return '' }
    if t.kind == 'struct' { return t.name }
    // A row's release is generated from the TABLE name, which rides in
    // the same slot a struct's does.
    if t.kind == 'table' { return t.name }
    if t.kind == 'arr' || t.kind == 'map' {
        if t.elem == null { return '' }
        if t.elem.kind == 'prim' { return t.elem.name }
        if t.elem.kind == 'struct' { return t.elem.name }
        return ''
    }
    return ''
}

text func cgFtyOfTy(t:Ty) {
    if t == null { return 'void' }
    if t.kind == 'prim' {
        if t.name == 'int' || t.name == 'float' || t.name == 'bool'
                || t.name == 'text' || t.name == 'blob' { return t.name }
        // The other handle-shaped primitives. Each is one `ptr` with a
        // release of its own, exactly as blob is, and leaving them out
        // meant a function taking one had NO encoded signature at all
        // -- so a bare reference to its name was refused, and
        // `'x.png'.callback(onImg)` had nothing to read the loader
        // choice off.
        if t.name == 'img' || t.name == 'aud' || t.name == 'ascii'
                || t.name == 'regex' || t.name == 'color' || t.name == 'font'
                || t.name == 'http' || t.name == 'socket' || t.name == 'url' {
            return t.name
        }
        return ''
    }
    if t.kind == 'arr' { return 'arr' }
    if t.kind == 'map' { return 'map' }
    if t.kind == 'struct' { return 'struct' }
    if t.kind == 'table' { return 'table' }
    if t.kind == 'thread' { return 'thread' }
    if t.kind == 'func' { return 'func' }
    return ''
}

text func cgFuncSig(t:Ty) {
    if t == null { return '' }
    if t.kind != 'func' { return '' }
    text out = ''
    int i = 0
    while i < t.params.length {
        text pf = cgFtyOfTy(t.params[i])
        if pf == '' || pf == 'void' { return '' }
        if i > 0 { out = out + ';' }
        out = out + `${pf}:${cgTyKeyOf(t.params[i])}`
        i++
    }
    text rf = cgFtyOfTy(t.elem)
    if rf == '' { return '' }
    return `${out}|${rf}:${cgTyKeyOf(t.elem)}`
}

// The same encoding built from a DECLARATION's own parameter list, so
// a bare reference to a function's name produces a value
// indistinguishable from one that arrived through a `func[...]`
// binding. Kept in a table of its own rather than widened out of
// FN_PARAMS, which a direct call reads and which deliberately spells
// a non-scalar parameter as '' (see its own comment).
text func cgSigOfDeclNode(d:Node) {
    arr[Node] ps = listOf(d, 'params')
    text out = ''
    int i = 0
    while i < ps.length {
        Ty pt = resolveTypeField(ps[i], 'type_expr')
        text pf = cgFtyOfTy(pt)
        if pf == '' || pf == 'void' { return '' }
        if i > 0 { out = out + ';' }
        out = out + `${pf}:${cgTyKeyOf(pt)}`
        i++
    }
    text rf = 'void'
    text rkey = ''
    Ty rt = resolveTypeField(d, 'return_type')
    // A void function's own return type resolves to a `prim` named
    // `void` rather than to nothing, so the check is on the NAME and
    // not on the pointer -- which cost an afternoon the first time.
    if rt != null {
        if rt.kind != 'prim' || rt.name != 'void' {
            rf = cgFtyOfTy(rt)
            if rf == '' || rf == 'void' { return '' }
            rkey = cgTyKeyOf(rt)
        }
    }
    return `${out}|${rf}:${rkey}`
}

// One parameter or the return of an encoded signature, as (fty, key).
text func cgSigFty(part:text) {
    arr[text] bits = part.split(':')
    return bits[0]
}

text func cgSigKey(part:text) {
    arr[text] bits = part.split(':')
    if bits.length < 2 { return '' }
    return bits[1]
}

arr[text] func cgSigParams(sig:text) {
    arr[text] halves = sig.split('|')
    arr[text] none = []
    if halves.length != 2 { return none }
    if halves[0] == '' { return none }
    return halves[0].split(';')
}

text func cgSigRet(sig:text) {
    arr[text] halves = sig.split('|')
    if halves.length != 2 { return '' }
    return halves[1]
}

// The LLVM payload type sitting behind a managed value's pointer, or
// '' when the type is not one of them. This is the shape the
// {refcount, payload} global header wraps -- the same layout
// festina_retain/festina_release expect, with the count at payload-8.
// A fresh, uniquely-owned heap block for a refcounted value: its own
// i64 refcount prefix set to 1, with the visible pointer GEP'd past it
// so every downstream GEP is unaffected. calloc zeroes the payload, so
// every field starts at its own zero exactly as a global's
// zeroinitializer storage does.
//
// sizeof comes from getelementptr-on-null, which is LLVM's own layout
// rule rather than a reimplementation of it.
//
// Untagged only. A struct that is a member of a pure-struct enum needs
// the wider {tag, refcount} header of claude.md #176; that is safe to
// ignore here only because EnumDecl is itself unported, so no program
// reaching this code has an enum at all.
text func cgFreshHeader(payload:text) {
    return cgFreshHeaderTagged(payload, '')
}

// claude.md #176: the same block, widened to sixteen extra bytes for a
// struct that is a member of a pure-struct enum -- TAG first, refcount
// second. In that order deliberately: the refcount word stays at
// exactly payload-8 whichever shape a given struct has, so retain and
// release, which only ever look there, need to know nothing about
// tagging at all. The tag sits one further word back, read only by
// `typeof` and by the field-access check.
text func cgFreshHeaderTagged(payload:text, tag:text) {
    if tag != '' {
        text tsz = cgTmp()
        cgOut(`  ${tsz} = getelementptr ${payload}, ptr null, i64 1`)
        text tszi = cgTmp()
        cgOut(`  ${tszi} = ptrtoint ptr ${tsz} to i64`)
        text ttotal = cgTmp()
        cgOut(`  ${ttotal} = add i64 ${tszi}, 16`)
        text traw = cgTmp()
        cgOut(`  ${traw} = call ptr @calloc(i64 1, i64 ${ttotal})`)
        cgOut(`  store ptr ${tag}, ptr ${traw}`)
        text rcP = cgTmp()
        cgOut(`  ${rcP} = getelementptr i8, ptr ${traw}, i64 8`)
        cgOut(`  store i64 1, ptr ${rcP}`)
        text tmade = cgTmp()
        cgOut(`  ${tmade} = getelementptr i8, ptr ${traw}, i64 16`)
        return tmade
    }
    text sz = cgTmp()
    cgOut(`  ${sz} = getelementptr ${payload}, ptr null, i64 1`)
    text szi = cgTmp()
    cgOut(`  ${szi} = ptrtoint ptr ${sz} to i64`)
    text total = cgTmp()
    cgOut(`  ${total} = add i64 ${szi}, 8`)
    text raw = cgTmp()
    cgOut(`  ${raw} = call ptr @calloc(i64 1, i64 ${total})`)
    cgOut(`  store i64 1, ptr ${raw}`)
    text made = cgTmp()
    cgOut(`  ${made} = getelementptr i8, ptr ${raw}, i64 8`)
    return made
}

text func cgPayloadFor(t:Ty) {
    if t == null { return '' }
    // claude.md #174: one trailing capacity field the plain shape does
    // not have, after an identical {length, data} prefix.
    if t.amortized { return '%struct._FestinaAmorArray' }
    if t.kind == 'arr' { return '%struct._FestinaArray' }
    if t.kind == 'map' { return '%struct._FestinaMap' }
    if t.kind == 'struct' { return `%struct.${t.name}` }
    return ''
}

// The Festina-level tag for a managed type, matching cgLtyOf above.
text func cgManagedFty(t:Ty) {
    if t == null { return '' }
    // claude.md #174: an amortized array is an `arr[T]` in every way
    // that matters here -- same fty, same element type, same release.
    if t.amortized { return 'arr' }
    if t.kind == 'arr' { return 'arr' }
    if t.kind == 'map' { return 'map' }
    if t.kind == 'struct' { return 'struct' }
    if t.kind == 'table' { return 'table' }
    if t.kind == 'enum' { return 'enum' }
    // claude.md #109: a blob carries the ordinary refcount header, so
    // the only thing the generic release cannot do for it is free the
    // path and byte buffer hanging off the payload -- exactly the shape
    // of a per-type cascade, except the runtime writes this one once
    // instead of codegen generating it per type.
    if t.kind == 'prim' {
        if t.name == 'blob' { return 'blob' }
        if t.name == 'regex' { return 'regex' }
        if t.name == 'ascii' { return 'ascii' }
        if t.name == 'img' { return 'img' }
        if t.name == 'aud' { return 'aud' }
        // claude.md #151/#162: each carries the identical i64 header,
        // so retain, reassignment, `free` and scope-exit release all
        // work on them unchanged -- only the destructor differs.
        if t.name == 'http' { return 'http' }
        if t.name == 'socket' { return 'socket' }
        if t.name == 'url' { return 'url' }
    }
    return ''
}

// ---------------------------------------------------------------------
// Scopes.
//
// Globals live in @name; a parameter or local lives in an alloca slot
// named %<name>.<uid>. Locals shadow globals, and a function's locals
// are cleared on entry -- there is no nested block scoping here yet,
// which is safe because semantic.py has already rejected any program
// where that would matter.

map[text] G_SLOT = {}
map[text] G_FTY = {}
map[text] L_SLOT = {}
map[text] L_FTY = {}
map[text] FN_RET = {}

// claude.md #202: `T?` -- the slots whose bookkeeping this compiler
// does not do.
//
// A manually-managed binding's RUNTIME REPRESENTATION is byte for byte
// an ordinary one's; that is the whole point of the feature, and it is
// why the flag is not part of the type. What `?` changes is only the
// AUTOMATIC parts -- the retain a declaration takes, the release at
// scope exit, the read-free-store an assignment performs -- so the
// answer is recorded per SLOT and consulted at exactly the handful of
// sites that emit those, leaving every type-shape dispatch in this file
// unaware that `?` exists at all.
map[int] CG_MANUAL = {}

// Each function's parameter types, joined by `|` -- see the
// registration site for why a call needs them.
map[text] FN_PARAMS = {}

// The second half of a refcounted return's release key: a struct's
// name, or a container's element type.
map[text] FN_RETKEY = {}

// Each function's whole signature, encoded by cgSigOfDeclNode, so the
// name can be read as a first-class value (claude.md #141).
map[text] FN_SIG = {}

// Struct field layout, keyed '<Struct>.<field>'. codegen.py reads this
// off `analyzed.structs`; here it is collected while the type
// definitions are emitted, which is the same information in the same
// order.
map[int] SF_IDX = {}
map[text] SF_LTY = {}
map[text] SF_FTY = {}
map[text] SF_SNAME = {}
// Each enum's members, joined by `|`, in declaration order.
map[text] EN_MEMBERS = {}
// Whether every member is a struct.
map[int] EN_PURE = {}
// The structs that are a member of at least one pure-struct enum, and
// so carry the widened header at every construction site.
map[int] CG_TAGGED = {}
// The release wrappers generated so far, by enum name.
map[int] CG_ENUM_REL = {}

map[text] SF_ETY = {}
// claude.md #174: which struct fields hold an AMORTIZED array. Its own
// table for the same reason the binding one is: the element type
// answers a different question, and every reader of that would
// otherwise have to strip a prefix it does not care about.
map[int] SF_AMOR = {}

// claude.md #332: which struct fields are `weak`. Keyed `Struct.field`
// like every other per-field table. A weak field holds its target
// without keeping it alive, its read is checked rather than plain, and
// -- the reason the feature exists -- cycle collection neither walks
// the edge nor counts it when deciding whether a type can form a cycle.
map[int] SF_WEAK = {}

// Struct names some declared weak field points AT. Only these pay the
// free-time notification that makes every weak reference to them read
// null from then on, which is what keeps a program with no weak field
// paying nothing (specification.md 13.5).
map[int] SF_WEAK_TARGET = {}

// Whether this program declares any weak field at all. Gates the four
// runtime declarations: emitting them unconditionally costs nothing at
// runtime and still changes the IR of every module, which in a
// byte-exact differential test is the whole of the difference between
// paying nothing and paying something.
bool CG_USES_WEAK = false

// claude.md #333: whether the expression being emitted right now is
// about to be used as a RECEIVER -- the base of a member access, read
// or write. A struct-typed field is created when it is reached as a
// receiver, which is what keeps `b.inner.n` working with nothing
// assigned, and read as it stands when it is not, so a terminal read
// answers null instead of creating the thing the question was about.
bool CG_RECV_CTX = false

// Structs every one of whose fields is a scalar. Only those can have a
// LOCAL yet: a struct with a struct/arr/map/text field is released
// through a generated per-type cascade wrapper rather than the plain
// festina_release, and a non-escaping one with a struct-typed field
// needs its FIELDS released even though its own storage is in the
// frame (festina/codegen.py's _StackStructFieldsOnly). Both are their
// own mechanisms; until they are ported, refusing is the honest
// answer.
map[int] SF_PLAIN = {}

// Each struct's field names in declaration order, joined by `|`.
map[text] SF_NAMES = {}

// Lazily-generated per-struct release cascades, cached by struct name
// -- registered BEFORE the field walk so a struct that reaches itself
// gets its own name back instead of generating a second wrapper.
map[text] CG_STRUCT_REL = {}

// The receiver cgFieldPtr last emitted. A field read through a base the
// expression OWNS is a borrowed pointer INTO something about to be
// released, so it is copied out first and the base released after --
// claude.md #117/#119. Set on every cgFieldPtr and read immediately by
// cgMemberRead, so the window in which it is live is one call wide.
Val CG_FIELD_BASE

// Whether cgFieldPtr's last answer is already the VALUE rather than a
// pointer to load it from. `img.width`/`img.height` are runtime calls,
// not field reads -- an img is a pointer to a box whose Cairo surface
// owns the real dimensions -- so there is nothing to dereference, and a
// caller that loaded from the returned i64 as though it were an address
// emitted a wild read that happened to typecheck.
bool CG_FIELD_DIRECT = false

// Whether the statement being emitted stands DIRECTLY in the program
// body rather than inside a block. Only a declaration there is a
// global; one inside a loop or an `if` at the top level is a local in
// main, even when the two share a name.
bool CG_AT_TOPLEVEL = false

// ---------------------------------------------------------------------
// claude.md #108/#117/#262: the member CHAIN.
//
// `mkOuter().inner.b.length` is three member loads over one owned call
// result, and exactly one release is owed for it. Deciding that release
// link by link gets it wrong in both directions at once: the base call
// is released by the innermost link, and the intermediate `.inner` --
// an alias INTO that base's graph, which the base's own cascade already
// frees -- is released a second time on the way out.
//
// So an INNER link parks its receiver instead of releasing it, and the
// OUTERMOST frame drains the park: it mints the escaping value's own
// ownership first (a refcounted one retains, a text one copies), then
// releases only the receivers whose emission actually minted something
// -- a call's fresh result, or a computed index this compiler already
// retained. An intermediate link is never in that set, which is the
// whole point of the filter.
//
// "Inner" is decided by AST node IDENTITY, not by "a chain is in
// flight": a member load reached while emitting a call ARGUMENT --
// `make(other.field).inner.n` -- belongs to no chain of its own, and
// treating it as one would move its release to a point that may never
// come. A struct is a reference in Festina, so `==` on two Node values
// is exactly the identity test the original spells `is`.
//
// CG_CHAIN_RECV holds nought or one node -- the receiver about to be
// emitted -- because Festina has no null struct binding to hold "none"
// in. Its EMPTY state is the "no chain" state.
arr[Node] CG_CHAIN_RECV = []
arr[Node] CG_PEND_E = []
arr[Val] CG_PEND_V = []

// Whether a parked receiver is one this expression may release: a
// call's own fresh result, or a value some earlier mint already handed
// a reference to. Everything else in a chain is borrowed.
bool func cgIsChainOwner(e:Node, v:Val) {
    if cgIsRefcounted(v.fty) == false { return false }
    if v.fresh { return true }
    if e == null { return false }
    return e.kind == 'Call'
}

// The `.length` drain: the parked bases and NOTHING else. The receiver
// type here (blob/text/ascii) is not the one whose value escapes, so
// there is nothing to mint -- and a non-empty park means the direct
// receiver is itself a member load, an alias into the parked graph,
// which the graph's own cascade already frees.
void func cgReleaseChainBases(pendE:arr[Node], pendV:arr[Val]) {
    int i = 0
    while i < pendE.length {
        Val pv = pendV[i]
        if cgIsChainOwner(pendE[i], pv) {
            cgOut(`  call void ${cgReleaseFnFor(pv.fty, cgRelKeyVal(pv))}(ptr ${pv.v})`)
        }
        i++
    }
}

// The full drain, for a frame that has a value escaping the chain.
// `out.fty == ''` means there is none -- a `.length` off an array,
// whose i64 owes the array nothing -- and then only the releases run.
Val func cgReleaseMemberChain(pendE:arr[Node], pendV:arr[Val],
                              objE:Node, objV:Val, out:Val) {
    arr[Node] es = []
    arr[Val] vs = []
    int i = 0
    while i < pendE.length {
        if cgIsChainOwner(pendE[i], pendV[i]) {
            es.push(pendE[i])
            vs.push(pendV[i])
        }
        i++
    }
    if cgIsChainOwner(objE, objV) {
        es.push(objE)
        vs.push(objV)
    }
    if es.length == 0 { return out }
    if cgIsRefcounted(out.fty) {
        cgOut(`  call void @festina_retain(ptr ${out.v})`)
        out.fresh = true
    } else if out.fty == 'text' {
        text owned = cgTmp()
        cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${out.v})`)
        out.v = owned
        out.fresh = true
    }
    int j = 0
    while j < vs.length {
        Val rv = vs[j]
        cgOut(`  call void ${cgReleaseFnFor(rv.fty, cgRelKeyVal(rv))}(ptr ${rv.v})`)
        j++
    }
    return out
}

// A thread's own state names, visible under their PLAIN spelling only
// while that thread's own bodies are being emitted. This is the tier
// the original's `state_env` occupies: between a body's own locals and
// the program's globals, so a thread's `int total` shadows a top-level
// one of the same name without either losing its own storage.
map[text] T_SLOT = {}
map[text] T_FTY = {}
map[text] T_ETY = {}
map[text] T_SNAME = {}

bool func cgIsLocal(name:text) {
    return L_SLOT[name] != null
}

text func cgSlotOf(name:text) {
    if L_SLOT[name] != null { return L_SLOT[name] }
    if T_SLOT[name] != null { return T_SLOT[name] }
    if G_SLOT[name] != null { return G_SLOT[name] }
    return ''
}

map[text] G_SNAME = {}
map[text] G_ETY = {}

// Lazily-generated per-element-type release cascades, cached by the
// element type so one is generated per type and not per site.
map[text] CG_ARR_REL = {}
// The ascii literals interned so far, and how many -- numbered
// separately from the text constants because they are a different
// section with a different shape.
map[text] CG_ASTR_MAP = {}
int CG_ASTR_N = 0
// The font records interned so far, keyed by their RESOLVED parts.
map[text] CG_FONTS = {}
int CG_FONT_N = 0
map[text] CG_ROW_REL = {}
map[text] CG_MAP_REL = {}

// Comparator trampolines, cached per element type (claude.md #184).
map[text] CG_SORT_TRAMP = {}

// JSON builders, cached by the target type's own spelling.
map[text] CG_FROMJSON = {}

// JSON walkers, cached by the type's own spelling.
map[text] CG_JSON = {}
map[text] L_SNAME = {}
map[text] L_ETY = {}

text func cgEtyOf(name:text) {
    if L_ETY[name] != null { return L_ETY[name] }
    if T_ETY[name] != null { return T_ETY[name] }
    if G_ETY[name] != null { return G_ETY[name] }
    return ''
}

// claude.md #174: which bindings hold an AMORTIZED array. Kept apart
// from the element type rather than spelled into it, because the two
// answer different questions and every reader of an element type would
// otherwise have to strip a prefix it does not care about.
map[int] L_AMOR = {}
map[int] G_AMOR = {}
map[int] T_AMOR = {}

bool func cgAmorOf(name:text) {
    if L_SLOT[name] != null { return L_AMOR[name] != null }
    if T_SLOT[name] != null { return T_AMOR[name] != null }
    return G_AMOR[name] != null
}

text func cgSnameOf(name:text) {
    if L_SNAME[name] != null { return L_SNAME[name] }
    if T_SNAME[name] != null { return T_SNAME[name] }
    if G_SNAME[name] != null { return G_SNAME[name] }
    return ''
}

text func cgFtyOf(name:text) {
    if L_FTY[name] != null { return L_FTY[name] }
    if T_FTY[name] != null { return T_FTY[name] }
    if G_FTY[name] != null { return G_FTY[name] }
    return ''
}

// ---------------------------------------------------------------------
// Output buffers.
//
// festina/codegen.py assembles the module from sections, and the order
// they are GENERATED in is not the order they are printed in: every
// function body is emitted before __festina_main, so the shared
// counters give function temps the lower numbers. Two buffers keep
// that straight; `CUR` aliases whichever one is being filled (an
// arr[T] is a reference, claude.md #79).

// Whether the block just emitted ended in a terminator of its own. A
// `return` ends its block, so the enclosing `if`/`while`/`for` must NOT
// then emit its usual fall-through branch -- LLVM allows exactly one
// terminator per basic block, and festina/codegen.py tracks the same
// thing as ctx["terminated"].
bool CG_TERM = false

// The label of the block currently being emitted into --
// festina/codegen.py's `cur_block`, kept for the same reason its own
// _start_block docstring gives: a phi's predecessor is the block the
// incoming value was actually computed in, which is NOT the label that
// block started with once the arm contains control flow of its own.
//
// Every phi here reads this rather than the label it branched to. The
// earlier version named the branch labels directly, which agreed with
// the original for every construct the port could then emit -- no arm
// contained a nested branch -- and would have started diverging
// silently the moment one did. Nested struct-field access is exactly
// that case: reading `b.origin.x` twice puts the second read's `load`
// in `field.done2`, not in `entry`.
text CG_BLOCK = ''

void func cgBlockLabel(l:text) {
    CG_BLOCK = l
    cgOut(`${l}:`)
}

// Whether statements are being emitted into a function body rather
// than into __festina_main's top level. A declaration's storage and
// its lifetime both depend on this.
bool CG_IN_FUNC = false

// claude.md #236: whether the program contains a `try` ANYWHERE. It is
// a whole-program property rather than a per-function one, because a
// throw unwinds through frames that know nothing about it -- every
// tracked binding in the program has to be registered as it is bound,
// or the throw walks past it. A program with none of them pays
// literally nothing: the IR is unchanged.
bool CG_HAS_TRY = false
// claude.md #341: the names declared as `test` groups. Needed even
// though this compiler never emits an assertion, because an ordinary
// build has to RECOGNISE one in order to remove it rather than fail on
// a callee it cannot resolve.
map[bool] TEST_NAMES = {}
// claude.md #341: whether this is the build `festina test` makes, with
// the assertions compiled IN. False for an ordinary build, where
// specification.md 11.7.3 removes every one of them. Set by
// irdumpf.f's own `--tests` argument, which is what gives the emitting
// half a differential at all.
bool CG_TESTS = false
// claude.md #341: the handful of characters the report's own rendering
// needs to emit by code point. Spelling them as escapes inside a
// literal would work; naming them keeps the escaping of THIS file's
// source out of a question about what the RENDERED text contains.
text LF_CH = (10).toChar()
text TAB_CH = (9).toChar()
text CR_CH = (13).toChar()
text DQUOTE_CH = (34).toChar()
text BSLASH_CH = (92).toChar()
text QUOTE_CH = (39).toChar()

// Set only while a THROW emits its own scope walk, so a try-frame
// marker in the range is left alone. See cgFreeOne.
bool CG_SKIP_TRY_POP = false

// Module-level globals a call SITE needs -- a regex literal's cached
// compilation, a dynamic regex()'s memo slot. They are emitted in
// their own section between the ordinary globals and the function
// definitions, and numbered in the order the sites are reached.
arr[text] CG_EXTRA = []
int CG_REGEX_CACHES = 0
int CG_REGEX_MEMOS = 0

// claude.md #116: whether any setTimeout/setInterval call was emitted.
// Only the SCHEDULING pair sets it -- clearing alone schedules
// nothing, so a program that only ever clears needs no loop to wait
// in, the same "only pay for what you use" rule loadImage() follows.
bool CG_USES_TIMERS = false

// claude.md #242: whether any sqlite() call was emitted. Together with
// a declared table it is what opens the database at all -- for a
// program that does neither, the close call at the end of main would
// be the ONLY live reference into the runtime's SQLite code, and on
// wasm the one thing keeping the whole vendored engine from being
// dropped by the linker.
bool CG_USES_SQLITE = false

// claude.md #95: whether any graphics CODE was emitted -- drawing,
// measuring, loading -- as opposed to anything needing a real window.
// The distinction is the whole point of that entry: painting the
// offscreen canvas and saving it needs no X server at all, so a
// headless program should not have a window opened on it. This flag
// registers the image decoder in main's prologue; the separate,
// narrower one below is what opens a window.
bool CG_USES_GRAPHICS_CODE = false

// claude.md #101: whether any audio value exists, which is what
// registers the audio decoder in main's prologue -- the same
// only-pay-for-what-you-use gate the image one has.
bool CG_USES_AUDIO = false

// claude.md #40/#178: whether this program needs a real WINDOW, which
// is a narrower question than whether it emits graphics code. Drawing
// paints the offscreen canvas and needs nothing; a declared window
// EVENT has nothing to deliver without one, and render() is the single
// call that presents.
bool CG_USES_WINDOW = false

// The window events declared, in DECLARATION order, as
// '<event>|<symbol>'. Order is not cosmetic: registration is emitted
// by walking this list, so a set would produce a different prologue
// from the original's.
arr[text] CG_EVENTS = []

// claude.md #40: the runtime registration each window event takes. A
// name absent from here still COMPILES -- a typo'd handler is dead
// code, not an error -- it simply never fires.
map[text] CG_EVENT_REG = {
    'mouseDown': 'festina_register_mouse_down_handler',
    'mouseUp': 'festina_register_mouse_up_handler',
    'mouse': 'festina_register_mouse_handler',
    'mouseWheelUp': 'festina_register_mouse_wheel_up_handler',
    'mouseWheelDown': 'festina_register_mouse_wheel_down_handler',
    'keyDown': 'festina_register_key_down_handler',
    'keyUp': 'festina_register_key_up_handler',
    'resize': 'festina_register_resize_handler',
    'close': 'festina_register_close_handler'
}

// claude.md #151: the four CONNECTION handlers, registered
// unconditionally rather than through the window-gated loop above.
// `socketMessage` is websocket frames, spelled apart from the
// thread-queue `message` it would otherwise collide with.
map[text] HTTP_EVENT_REG = {
    'request': 'festina_register_request_handler',
    'upgrade': 'festina_register_upgrade_handler',
    'socketMessage': 'festina_register_message_handler',
    'socketClose': 'festina_register_socketclose_handler'
}

// The order they are registered in, which is the original's and not
// the declaration order -- a map has no order of its own to walk.
arr[text] HTTP_EVENT_ORDER = ['request', 'upgrade', 'socketMessage', 'socketClose']

// When non-empty, the symbol and return type cgFunc emits INSTEAD of
// the ones it would derive from the declaration's own name. An event
// handler is an ordinary function body under a different symbol with
// no return type, so it goes through cgFunc rather than through a
// second copy of the parameter-binding loop -- whose uid ordering is
// observable and would drift the day one copy was touched and the
// other was not. Consumed once and cleared, so every other caller sees
// exactly the behaviour it always had.
text CG_FN_SYMBOL = ''
text CG_FN_RET = ''

// claude.md #210: the key a function body's own signature is registered
// under, when that is not its source name. A thread-private function
// needs one -- two threads may each declare a `helper`, and a top-level
// one may exist besides -- so the tables are keyed by the mangled name
// and this is how the body finds its own entry. Consumed one-shot, like
// the symbol above.
text CG_FN_KEY = ''

// The mangled names of every thread-private function, and the prefix a
// call inside the thread being emitted right now should try first. A
// private function SHADOWS a top-level one of the same name, which is
// the analyzer's own scoping (a thread's function scope is a child of
// the program's), so this is consulted before the flat table.
map[int] CG_TH_FN = {}
text CG_TH_FN_PREFIX = ''

// The name a call inside a thread body actually resolves to.
text func cgCallName(name:text) {
    if CG_TH_FN_PREFIX == '' { return name }
    text m = `${CG_TH_FN_PREFIX}${name}`
    if CG_TH_FN[m] != null { return m }
    return name
}

// The declared threads in source order, which is the order main's own
// prologue registers and spawns them in.
arr[text] CG_THREADS = []
// Each thread's inbound payload descriptor, keyed by thread name --
// '<fty>|<key>', or '' for a thread that declared no `on message`.
map[text] CG_TH_IN = {}

// Whether a name is a declared thread AT ALL, which CG_TH_IN cannot
// answer: a thread with no `on message` has an EMPTY descriptor, and an
// empty text reads equal to null (todo.md's own open bug), so a
// membership test through that map silently misses exactly those
// threads -- `worker.kill()` on a thread whose whole body is a
// DatabaseURL compiled as an ordinary method call on an unknown
// receiver. One map answers "is this a thread", the other "what does it
// receive", and only the first is a membership question.
map[int] CG_TH_DECL = {}
bool CG_USES_THREADS = false

// claude.md #199: a thread's OWN database. `DatabaseURL = '<literal>'`
// at the top of a thread body gives that thread a private sqlite3*,
// opened on its own OS thread in its on_load adapter and closed by a
// trampoline the runtime calls when the worker stops. Keyed by thread
// name, holding the literal path; a thread that declared none is absent
// and every `sqlite()` in it reads main's `@__festina_db` as usual.
//
// It has to be a handle of its own rather than a shared one: sqlite3*
// is not safe to use from two threads at once, and the cached prepared
// statements hanging off it are per-connection.
map[text] CG_TH_DB = {}

// Which sqlite3* global a `sqlite()` being emitted right now reads
// from. Set for the whole of one thread's body -- handlers and private
// functions alike -- and back to main's own between them.
text CG_CUR_DB = '@__festina_db'
// claude.md #208: the ONE program-wide top-level `on message` handler
// and the type it receives. Every thread's outbound queue drains here,
// so this is a single symbol rather than a per-thread callback.
text CG_MAIN_MSG_SYM = ''
text CG_MAIN_MSG_IN = ''
// The handle global of the thread whose body is being emitted right
// now, or '' outside any -- what a bare `postMessage(x)` posts from.
text CG_THREAD_HANDLE = ''
// And its NAME, which is what a `t.reply(x)` inside that body needs:
// the reply type is the target's, and the target of a reply made while
// handling a message is whoever is handling it.
text CG_THREAD_NAME = ''

// claude.md #217: each target's REPLY type, keyed by thread name, plus
// main's own -- descriptors in the same '<fty>|<key>' spelling an
// inbound payload uses.
//
// The original INFERS these in semantic analysis, from the first
// `.reply(x)` in each receiving context, and hands codegen the answer.
// This port has no access to that inference, so it reads the same fact
// off the other end of the same rule: a send to a target that replies
// must chain `.callback(fn)`, and `fn`'s own declared parameter is
// exactly the type that reply carries. Scanning for the callbacks is
// therefore equivalent, and needs nothing the port does not already
// have -- see cgDiscoverReplyTypes.
map[text] CG_TH_REPLY = {}
text CG_MAIN_REPLY = ''
// The reply trampolines generated so far, keyed by the descriptor they
// unbox -- one per target TYPE, not per send site, since every site
// aiming at the same target shares that target's single reply type.
map[text] CG_REPLY_TRAMP = {}
// claude.md #222: a bare send's own reply is marshaled onto main
// through the async-io worker pool, so a program using that form needs
// those hooks registered even if it touches no other async io at all.
bool CG_USES_ASYNC_IO = false

// claude.md #151/#160/#166: whether this program touches the HTTP
// runtime at all -- openPort/closePort, one of the four connection
// handlers, `.send()`, or an http value of any kind. It decides which
// blocking loop main ends in, and whether the service hooks are
// registered at all; a program with none of that links none of it.
//
// CG_USES_HTTPS is the narrower signal: mbedTLS is actually needed.
// A `.send()` sets it unconditionally, because a URL's scheme is a
// runtime string and no compiler can read it in advance.
bool CG_USES_HTTP = false
bool CG_USES_HTTPS = false

// The four connection handlers, by symbol -- '' for one this program
// never declared. Unlike a window event these are registered
// unconditionally rather than through the graphics-gated loop: a
// connection has nothing to do with a window.
map[text] CG_HTTP_HANDLERS = {}

// claude.md #212: which threads declared a connection handler of their
// own, and so need a real HTTP context on their own OS thread -- and
// which handlers each declared, joined by `|`, so its own on_load can
// register exactly those.
map[int] CG_TH_HTTP = {}
map[text] CG_TH_HTTP_NAMES = {}

// claude.md #209: the declared thread POOLS -- how many instances each
// has, and the inbound descriptor they all share. A pool is N fully
// independent threads with one declared body between them, so the
// instances themselves live in CG_THREADS under mangled names like any
// other thread; only the receiver NAME written in the source needs
// these two, and only to decide which handle an index or a round-robin
// pick resolves to.
map[int] CG_POOL_N = {}
map[text] CG_POOL_IN = {}

// What cgFunc should emit right after the entry label, before it binds
// a single parameter: '' for an ordinary body, or one of the four
// adapter shapes below. Consumed (and cleared) by cgFunc itself, the
// same one-shot handshake CG_FN_SYMBOL/CG_FN_RET already use, because
// cgFunc is shared with every other body in the program and takes only
// the node it emits.
text CG_FN_PRE = ''
// The thread whose adapter that is -- '' for main's own `on message`,
// which needs the identical unboxing but no thread context of its own.
text CG_FN_PRE_NAME = ''
// And its declaration node, which is where the state initializers an
// on_load prologue runs actually live.
Node CG_FN_PRE_DECL = null
// The parameter list cgFunc should emit INSTEAD of the one its own
// parameters spell. An `on message` adapter is reached from the C
// runtime as (sender, payload), not as the two already-typed values its
// handler body sees.
text CG_FN_SIG = ''


// claude.md #91: every CSS colour name this language understands, and
// the hex its components come from. Kept as DATA rather than derived,
// because it is data -- the same 148 names the original resolves
// against, and a port that recognized a different set would compile a
// different language rather than merely a different compiler.
//
// The table is the whole of it: `resolve` below is a case fold, a
// `none` check, a hex branch and a lookup.
// claude.md #328: the eight text methods, as
// '<runtime function>|<result LLVM type>|<argument kinds>|<result fty>'.
// The argument kinds are one character each -- 'p' for a text pointer,
// 'i' for an int -- which is both the call's own spelling and the test
// for which arguments are text temporaries needing a free afterwards.
map[text] TEXT_M_FN = {
    'slice': 'festina_text_slice|ptr|ii|text',
    'indexOf': 'festina_text_index_of|i64|pi|int',
    'startsWith': 'festina_text_starts_with|i8|p|bool',
    'endsWith': 'festina_text_ends_with|i8|p|bool',
    'toLowerCase': 'festina_text_to_lower|ptr||text',
    'toUpperCase': 'festina_text_to_upper|ptr||text',
    'repeat': 'festina_text_repeat|ptr|i|text',
    'toFloat': 'festina_text_to_float|double||float'
}

map[text] CG_CSS_COLORS = {
    'aliceblue': 'f0f8ff', 'antiquewhite': 'faebd7', 'aqua': '00ffff',
    'aquamarine': '7fffd4', 'azure': 'f0ffff', 'beige': 'f5f5dc',
    'bisque': 'ffe4c4', 'black': '000000', 'blanchedalmond': 'ffebcd',
    'blue': '0000ff', 'blueviolet': '8a2be2', 'brown': 'a52a2a',
    'burlywood': 'deb887', 'cadetblue': '5f9ea0', 'chartreuse': '7fff00',
    'chocolate': 'd2691e', 'coral': 'ff7f50', 'cornflowerblue': '6495ed',
    'cornsilk': 'fff8dc', 'crimson': 'dc143c', 'cyan': '00ffff',
    'darkblue': '00008b', 'darkcyan': '008b8b',
    'darkgoldenrod': 'b8860b', 'darkgray': 'a9a9a9',
    'darkgreen': '006400', 'darkgrey': 'a9a9a9', 'darkkhaki': 'bdb76b',
    'darkmagenta': '8b008b', 'darkolivegreen': '556b2f',
    'darkorange': 'ff8c00', 'darkorchid': '9932cc', 'darkred': '8b0000',
    'darksalmon': 'e9967a', 'darkseagreen': '8fbc8f',
    'darkslateblue': '483d8b', 'darkslategray': '2f4f4f',
    'darkslategrey': '2f4f4f', 'darkturquoise': '00ced1',
    'darkviolet': '9400d3', 'deeppink': 'ff1493',
    'deepskyblue': '00bfff', 'dimgray': '696969', 'dimgrey': '696969',
    'dodgerblue': '1e90ff', 'firebrick': 'b22222',
    'floralwhite': 'fffaf0', 'forestgreen': '228b22',
    'fuchsia': 'ff00ff', 'gainsboro': 'dcdcdc', 'ghostwhite': 'f8f8ff',
    'gold': 'ffd700', 'goldenrod': 'daa520', 'gray': '808080',
    'green': '008000', 'greenyellow': 'adff2f', 'grey': '808080',
    'honeydew': 'f0fff0', 'hotpink': 'ff69b4', 'indianred': 'cd5c5c',
    'indigo': '4b0082', 'ivory': 'fffff0', 'khaki': 'f0e68c',
    'lavender': 'e6e6fa', 'lavenderblush': 'fff0f5',
    'lawngreen': '7cfc00', 'lemonchiffon': 'fffacd',
    'lightblue': 'add8e6', 'lightcoral': 'f08080', 'lightcyan': 'e0ffff',
    'lightgoldenrodyellow': 'fafad2', 'lightgray': 'd3d3d3',
    'lightgreen': '90ee90', 'lightgrey': 'd3d3d3', 'lightpink': 'ffb6c1',
    'lightsalmon': 'ffa07a', 'lightseagreen': '20b2aa',
    'lightskyblue': '87cefa', 'lightslategray': '778899',
    'lightslategrey': '778899', 'lightsteelblue': 'b0c4de',
    'lightyellow': 'ffffe0', 'lime': '00ff00', 'limegreen': '32cd32',
    'linen': 'faf0e6', 'magenta': 'ff00ff', 'maroon': '800000',
    'mediumaquamarine': '66cdaa', 'mediumblue': '0000cd',
    'mediumorchid': 'ba55d3', 'mediumpurple': '9370db',
    'mediumseagreen': '3cb371', 'mediumslateblue': '7b68ee',
    'mediumspringgreen': '00fa9a', 'mediumturquoise': '48d1cc',
    'mediumvioletred': 'c71585', 'midnightblue': '191970',
    'mintcream': 'f5fffa', 'mistyrose': 'ffe4e1', 'moccasin': 'ffe4b5',
    'navajowhite': 'ffdead', 'navy': '000080', 'oldlace': 'fdf5e6',
    'olive': '808000', 'olivedrab': '6b8e23', 'orange': 'ffa500',
    'orangered': 'ff4500', 'orchid': 'da70d6', 'palegoldenrod': 'eee8aa',
    'palegreen': '98fb98', 'paleturquoise': 'afeeee',
    'palevioletred': 'db7093', 'papayawhip': 'ffefd5',
    'peachpuff': 'ffdab9', 'peru': 'cd853f', 'pink': 'ffc0cb',
    'plum': 'dda0dd', 'powderblue': 'b0e0e6', 'purple': '800080',
    'rebeccapurple': '663399', 'red': 'ff0000', 'rosybrown': 'bc8f8f',
    'royalblue': '4169e1', 'saddlebrown': '8b4513', 'salmon': 'fa8072',
    'sandybrown': 'f4a460', 'seagreen': '2e8b57', 'seashell': 'fff5ee',
    'sienna': 'a0522d', 'silver': 'c0c0c0', 'skyblue': '87ceeb',
    'slateblue': '6a5acd', 'slategray': '708090', 'slategrey': '708090',
    'snow': 'fffafa', 'springgreen': '00ff7f', 'steelblue': '4682b4',
    'tan': 'd2b48c', 'teal': '008080', 'thistle': 'd8bfd8',
    'tomato': 'ff6347', 'turquoise': '40e0d0', 'violet': 'ee82ee',
    'wheat': 'f5deb3', 'white': 'ffffff', 'whitesmoke': 'f5f5f5',
    'yellow': 'ffff00', 'yellowgreen': '9acd32'
}

// claude.md #91: a font LITERAL resolved to a pointer to a static
// record holding its already-parsed parts. The whole thing lands in
// read-only data, so declaring a font costs the compiled program
// nothing at all and changeFont passes one pointer.
//
// Identical literals share a constant, cached by the RESOLVED parts
// rather than by source text -- so 'bold 13px arial' and
// 'arial bold 13px' collapse together, which is also why order does
// not matter in the shorthand at all.
text func cgFontConst(lit:text) {
    arr[text] words = lit.split(' ')
    int px = 0
    bool slant = false
    bool weight = false
    text family = ''
    int i = 0
    while i < words.length {
        text w = words[i]
        text low = cgLowerAscii(w)
        if low == 'italic' || low == 'oblique' {
            slant = true
        } else if low == 'bold' || low == 'bolder' {
            weight = true
        } else if low == 'normal' || low == 'regular' {
            // Accepted and carries no information, exactly as in CSS:
            // it names the default rather than changing anything.
            px = px
        } else if cgFontPx(low) >= 0 {
            px = cgFontPx(low)
        } else if family == '' {
            // Kept in the source's own case: family names are matched
            // case-insensitively by fontconfig, but preserving what
            // was written keeps the generated IR readable.
            family = w
        }
        i++
    }
    int sl = 0
    if slant { sl = 1 }
    int we = 0
    if weight { we = 1 }
    text key = `${px}|${sl}|${we}|${family}`
    if CG_FONTS[key] != null { return CG_FONTS[key] }
    text name = `@.font.${CG_FONT_N}`
    CG_FONT_N++
    CG_FONTS[key] = name
    text famRef = 'null'
    if family != '' { famRef = cgStringConst(family) }
    CG_EXTRA.push(`${name} = private constant %struct._FestinaFont { i64 ${px}, i64 ${sl}, i64 ${we}, ptr ${famRef} }`)
    return name
}

// The pixel size a word names, or -1 if it names none. `14px` and a
// bare `14` both count; anything else does not.
int func cgFontPx(w:text) {
    text digits = w
    if w.length > 2 {
        text tail = ''
        int t = w.length - 2
        while t < w.length {
            tail = tail + w.charCodeAt(t).toChar()
            t++
        }
        if tail == 'px' {
            digits = ''
            int d = 0
            while d < w.length - 2 {
                digits = digits + w.charCodeAt(d).toChar()
                d++
            }
        }
    }
    if digits == '' { return 0 - 1 }
    int k = 0
    while k < digits.length {
        int c = digits.charCodeAt(k)
        if c < 48 || c > 57 { return 0 - 1 }
        k++
    }
    return digits.toInt()
}

// claude.md #91: a colour LITERAL resolved to the packed 0xRRGGBB
// integer a `color` value IS. Negative means "no colour at all".
//
// Packing is what makes a colour cost one register instead of three,
// and `a == b` a single integer compare; unpacking is three shift and
// mask pairs in the runtime, paid once per fillStyle rather than per
// pixel. Spelled as arithmetic here because Festina has no bitwise
// operators -- r * 65536 + g * 256 + b is the same number
// `(r << 16) | (g << 8) | b` names.
//
// Answers '' for anything this language does not recognize, which the
// caller turns into an error naming the offending value: there is
// deliberately no runtime resolver to fall back on, so a colour that
// cannot be resolved at compile time cannot be resolved at all.
text func cgColorValue(lit:text) {
    text s = cgLowerAscii(lit.trim())
    if s == '' { return '' }
    if s == 'none' || s == 'transparent' { return '-1' }
    // Read through charCodeAt rather than `s[0]`, because this file is
    // compiled by the compiler it defines and that one does not index
    // a text yet. Writing the shorter spelling here stops the whole
    // module self-hosting, which is a far louder failure than it looks
    // -- it was measured as a 160,000-line coverage collapse, not as a
    // syntax error.
    if s.charCodeAt(0) == 35 {
        text h = ''
        int i = 1
        while i < s.length {
            h = h + s.charCodeAt(i).toChar()
            i++
        }
        // `#abc` expands to `#aabbcc`, the same doubling CSS does.
        if h.length == 3 {
            int d0 = h.charCodeAt(0)
            int d1 = h.charCodeAt(1)
            int d2 = h.charCodeAt(2)
            h = d0.toChar() + d0.toChar() + d1.toChar() + d1.toChar()
                + d2.toChar() + d2.toChar()
        }
        if h.length != 6 { return '' }
        return cgPackHex(h)
    }
    if CG_CSS_COLORS[s] == null { return '' }
    return cgPackHex(CG_CSS_COLORS[s])
}

// Six hex digits to the packed integer, or '' if any of them is not a
// hex digit at all.
text func cgPackHex(h:text) {
    int acc = 0
    int i = 0
    while i < 6 {
        int d = cgHexDigit(h.charCodeAt(i))
        if d < 0 { return '' }
        acc = acc * 16 + d
        i++
    }
    return `${acc}`
}

int func cgHexDigit(code:int) {
    if code >= 48 && code <= 57 { return code - 48 }
    if code >= 97 && code <= 102 { return code - 87 }
    return 0 - 1
}

// A to Z folded to a to z, and nothing else touched. Festina has no
// case-folding method of its own, and a colour name is matched
// case-insensitively, so the fold is written out here rather than
// assumed away.
text func cgLowerAscii(v:text) {
    text out = ''
    int i = 0
    while i < v.length {
        int code = v.charCodeAt(i)
        if code >= 65 && code <= 90 { code = code + 32 }
        out = out + code.toChar()
        i++
    }
    return out
}

// claude.md #134/#234: the img-method counterparts of the canvas
// operations, each retargeted at the RECEIVER image's own surface
// rather than the shared canvas. Spelled '<arity>:<fn>:<ltys>' and
// joined by ';', because several of them take more than one argument
// count and the function differs per count.
map[text] CG_IMAGE_OPS = {
    'translate': '2:festina_image_translate:i64,i64',
    'rotate': '1:festina_image_rotate:double',
    'scale': '2:festina_image_scale:double,double',
    'resetTransform': '0:festina_image_reset_transform:',
    'saveState': '0:festina_image_save_state:',
    'restoreState': '0:festina_image_restore_state:',
    'clear': '0:festina_image_clear:',
    'clearRect': '4:festina_image_clear_rect:i64,i64,i64,i64',
    'clearCircle': '3:festina_image_clear_circle:i64,i64,i64',
    'clearPixel': '2:festina_image_clear_pixel:i64,i64',
    '__blendRow': '8:festina_image_blend_row:i64,i64,i64,ptr,i64,i64,i64,double',
    '__blendRowWords': '5:festina_image_blend_row_words:i64,i64,i64,ptr,ptr',
    '__clearRow': '4:festina_image_clear_row:i64,i64,i64,ptr',
    'drawImage': '3:festina_image_draw_image:ptr,i64,i64;5:festina_image_draw_image_scaled:ptr,i64,i64,i64,i64'
}

// claude.md #94/#180: the canvas operations that are a name, a runtime
// function and a fixed argument list -- nothing else. Spelled
// '<fn>|<lty>,<lty>,...', with an empty tail for the no-argument ones,
// because a map of two parallel lists would let the two drift.
//
// render(), enterFullscreen() and exitFullscreen() are deliberately
// ABSENT: they are the three here that need a real GUI, which changes
// main's own shape, and a port that emitted the call without that
// change would be silently wrong rather than merely incomplete.
map[text] CG_CANVAS_OPS = {
    'clearCanvas': 'festina_clear_canvas|',
    'clearRect': 'festina_clear_rect|i64,i64,i64,i64',
    'clearCircle': 'festina_clear_circle|i64,i64,i64',
    'clearPixel': 'festina_clear_pixel|i64,i64',
    'setClientWidth': 'festina_set_client_width|i64',
    'setClientHeight': 'festina_set_client_height|i64',
    'beginPath': 'festina_begin_path|',
    'moveTo': 'festina_move_to|i64,i64',
    'lineTo': 'festina_line_to|i64,i64',
    'curveTo': 'festina_curve_to|i64,i64,i64,i64,i64,i64',
    'closePath': 'festina_close_path|',
    'fillPath': 'festina_fill_path|',
    'strokePath': 'festina_stroke_path|',
    'translate': 'festina_translate|i64,i64',
    'rotate': 'festina_rotate|double',
    'scale': 'festina_scale|double,double',
    'resetTransform': 'festina_reset_transform|',
    'saveState': 'festina_save_state|',
    'restoreState': 'festina_restore_state|',
    'fillAlpha': 'festina_set_alpha|double',
    'fillLinearGradient': 'festina_fill_linear_gradient|i64,i64,i64,i64,i64,i64',
    'fillRadialGradient': 'festina_fill_radial_gradient|i64,i64,i64,i64,i64',
    'showCursor': 'festina_show_cursor|',
    'hideCursor': 'festina_hide_cursor|',
    // claude.md #95/#180: the three that need a real GUI. They sit in
    // the same table as the rest and are separated by CG_WINDOW_OPS
    // below, because what distinguishes them is not their shape but
    // what they do -- presenting, rather than painting.
    'render': 'festina_render|',
    'enterFullscreen': 'festina_enter_fullscreen|',
    'exitFullscreen': 'festina_exit_fullscreen|'
}

// The three canvas operations that need a window rather than merely a
// surface. Everything else in the table above paints the offscreen
// canvas and opens nothing.
map[int] CG_WINDOW_OPS = {
    'render': 1, 'enterFullscreen': 1, 'exitFullscreen': 1
}

// claude.md #29-31: every declared `table`, in declaration order, and
// its columns -- names and SQL types, each '|'-joined, neither of
// which an identifier can contain. Recorded at declaration and spent
// in main's own prologue, where one festina_sync_table call per table
// brings the real database's schema up to the source's.
//
// Declaration ORDER is what the separate array is for. A map's own
// iteration order is not the source's, and the sync calls -- and the
// two globals each one needs -- have to come out in the order the
// original's own `analyzed.tables` does, which is registration order.
arr[text] TBL_ORDER = []
map[text] TBL_COLS = {}
map[text] TBL_TYPES = {}
// Kept separately rather than counted back out of the joined strings,
// because a table with no columns at all joins to the empty text and a
// split of that answers one, not zero.
map[int] TBL_NCOLS = {}
// Per-column, keyed '<Table>.<column>': the slot index and the
// festina-level type. A row's slots are flat 8-byte cells in
// declaration order, so the index IS the offset divided by eight --
// unlike a struct, whose fields are laid out by LLVM.
map[int] TBL_ARRAYS = {}
// claude.md #112: the query-column globals already emitted for a
// STRUCT, and the row converters already generated. Separate from the
// table ones because a struct and a table may share a name in neither
// direction here -- they are different namespaces of globals.
map[int] CG_QARRAYS = {}
map[int] CG_ROWCONV = {}
// claude.md #70: the `DatabaseURL = <expr>` directive's own value
// expression, or null. Not a statement the program runs: it is lifted
// out of the body and evaluated in main's prologue instead, ahead of
// festina_db_open -- and so ahead of every ordinary global's own
// initializer, which is why referencing another global from it would
// read a zero rather than that global's value.
Node CG_DB_URL = null
map[int] TB_IDX = {}
map[text] TB_FTY = {}

// The function currently being emitted, and its return type. A
// `return null` takes its type from the signature rather than from
// anything at the return site, which is the only thing these are for.
text CG_FUNC_NAME = ''
text CG_FUNC_RET = ''

// Values needing a free when their scope ends, and where each scope
// began. festina/codegen.py keeps the same thing as a frame stack and
// frees "down to" a given frame; this is that, with the frames as
// indices into one flat list.
//
// Frees are emitted in DECLARATION order, not reverse -- read off the
// original's output for two locals in one block, not assumed.
arr[text] CG_LIVE = []
arr[int] CG_FRAME = []

// A function's own escaping `text` parameters, freed AFTER every
// block-scoped local rather than before.
//
// That order is measured, not reasoned about, and it is the opposite of
// what the flat list above would give: a function with an escaping text
// parameter `a` and a body local `loc` frees `loc` first and `a`
// second, on the return path and the fall-through path alike. A
// parameter is bound outside the body's own scope, so the body's scope
// ends first -- obvious in hindsight and easy to get backwards, which
// is why it was read off the original's output before anything was
// written.
arr[text] CG_PARAM_LIVE = []

// The innermost loop's `continue` label, `break` label, and the frame
// depth to unwind to, joined -- festina/codegen.py's own
// `_loop_targets`. The depth is recorded BEFORE the body's frame is
// pushed, and a break frees down to exactly that: an outer local
// merely USED inside the loop, rather than declared inside it, is not
// this loop's to free.
arr[text] CG_LOOPS = []

// The escaping-name set for the body currently being emitted --
// festina/codegen.py's `_current_escaping_names`. Saved and restored
// around a nested function rather than reset, for the reason that one
// documents: a FuncDecl inside another body re-enters the emitter one
// level deeper while the outer body is still being walked, and a bare
// reset would silently turn the outer function's tracked locals back
// into leaks for everything left to emit after it.
map[int] CG_ESC = {}

bool func cgEscapes(name:text) {
    return CG_ESC[name] != null
}

void func cgFreeParams() {
    int popped = 0
    int i = 0
    while i < CG_PARAM_LIVE.length {
        if cgFreeOne(CG_PARAM_LIVE[i]) { popped++ }
        i++
    }
    if popped > 0 {
        if CG_HAS_TRY {
            cgOut(`  call void @festina_cleanup_pop_n(i64 ${popped})`)
        }
    }
}

arr[text] CG_FUNCS = []
arr[text] CG_MAIN = []
arr[text] CUR = []

void func cgOut(line:text) {
    if CG_UNPORTED { return }
    CUR.push(line)
}

// A block's statements. parseBlock wraps them in a Block node rather
// than storing a bare list, so a statement body is reached through two
// hops, not one.
arr[Node] func cgBlockStmts(b:Node) {
    arr[Node] empty = []
    if b == null { return empty }
    if b.kind != 'Block' { return empty }
    return listOf(b, 'body')
}

// ---------------------------------------------------------------------
// Alloca hoisting.
//
// claude.md #191: every static alloca moves to the top of its
// function's entry block, so a slot declared inside a loop is
// allocated once per call instead of once per iteration. This is a
// post-pass over the finished text in festina/codegen.py and it is one
// here too, for the same reason: it is a property of the module, not of
// any one statement, and doing it inline would mean knowing a local's
// existence before reaching its declaration.
//
// A dynamic alloca -- one whose element count is an SSA value rather
// than a constant -- is left alone, because moving it would change how
// much stack a single execution reserves. Neither generator emits one
// today; the guard keeps a future one safe by construction.
bool func cgIsStaticAlloca(line:text) {
    if line.length < 4 { return false }
    if line.charCodeAt(0) != 32 { return false }
    if line.charCodeAt(1) != 32 { return false }
    if line.charCodeAt(2) != 37 { return false }
    arr[text] halves = line.split(' = alloca ')
    if halves.length != 2 { return false }
    arr[text] chunks = halves[1].split(',')
    int i = 1
    while i < chunks.length {
        int j = 0
        while j < chunks[i].length {
            if chunks[i].charCodeAt(j) == 37 { return false }
            j++
        }
        i++
    }
    return true
}

bool func cgOpensDefine(line:text) {
    if line.length < 8 { return false }
    if line.split(' ')[0] != 'define' { return false }
    return line.charCodeAt(line.length - 1) == 123
}

bool func cgIsLabelLine(line:text) {
    if line.length < 2 { return false }
    if line.charCodeAt(0) == 32 { return false }
    return line.charCodeAt(line.length - 1) == 58
}

arr[text] func cgHoistAllocas(src:arr[text]) {
    arr[text] out = []
    arr[text] body = []
    bool inDefine = false
    int i = 0
    while i < src.length {
        text line = src[i]
        if inDefine == false {
            out.push(line)
            if cgOpensDefine(line) {
                inDefine = true
                arr[text] fresh = []
                body = fresh
            }
            i++
            continue
        }
        if line == '}' {
            arr[text] hoisted = []
            arr[text] kept = []
            int b = 0
            while b < body.length {
                if cgIsStaticAlloca(body[b]) { hoisted.push(body[b]) }
                else { kept.push(body[b]) }
                b++
            }
            // Insertion point: after the entry label when the block has
            // one, which this generator always emits.
            int insertAt = 0
            if kept.length > 0 {
                if cgIsLabelLine(kept[0]) { insertAt = 1 }
            }
            int k = 0
            while k < insertAt {
                out.push(kept[k])
                k++
            }
            int h = 0
            while h < hoisted.length {
                out.push(hoisted[h])
                h++
            }
            int k2 = insertAt
            while k2 < kept.length {
                out.push(kept[k2])
                k2++
            }
            out.push(line)
            inDefine = false
            i++
            continue
        }
        body.push(line)
        i++
    }
    return out
}

// ---------------------------------------------------------------------
// Expressions.

Val func cgExpr(e:Node) {
    Val none
    if CG_STUCK { return none }
    if e == null {
        cgUnported('missing expression')
        return none
    }

    if e.kind == 'NumberLit' {
        // The parser keeps only the literal's text, not the lexer's
        // int/float tag -- and a '.' is exactly what the lexer used to
        // decide, with its float normalization always leaving one digit
        // after the point, so the same test recovers the same answer.
        text raw = fieldOf(e, 'value').raw
        bool isFloat = false
        int i = 0
        while i < raw.length {
            if raw.charCodeAt(i) == 46 { isFloat = true }
            i++
        }
        if isFloat {
            float f = cgParseFloat(raw)
            if CG_NUM_OK == false {
                cgUnported('float literal outside the exact-conversion window')
                return none
            }
            return cgVal(cgDoubleHex(f), 'double', 'float')
        }
        if raw.length > 18 {
            cgUnported('integer literal too long to convert')
            return none
        }
        return cgVal(`${raw.toInt()}`, 'i64', 'int')
    }

    if e.kind == 'BoolLit' {
        if fieldOf(e, 'value').raw == 'true' { return cgVal('1', 'i8', 'bool') }
        return cgVal('0', 'i8', 'bool')
    }

    if e.kind == 'StringLit' {
        return cgVal(cgStringConst(rawText(e, 'value')), 'ptr', 'text')
    }

    // A `null` with no declared type in reach. `null` is only valid IR
    // for a pointer type, which covers every Festina type that can get
    // here at all -- int/float/bool always have a context, because
    // their nulls are ordinary constants and there is nowhere to put
    // one without knowing which. See cgExprExpecting for that half.
    if e.kind == 'NullLit' {
        return cgVal('null', 'ptr', 'null')
    }

    // claude.md #176: `typeof x`.
    if e.kind == 'TypeofExpr' { return cgTypeof(e) }

    if e.kind == 'Identifier' {
        text name = rawText(e, 'name')
        text slot = cgSlotOf(name)
        text fty = cgFtyOf(name)
        // claude.md #141: a bare reference to a FUNCTION's own name,
        // not immediately called. The global symbol IS the value --
        // LLVM already treats a function symbol as a plain `ptr`
        // constant, so there is no address-of step and nothing to
        // load, unlike a variable's own storage. Checked only when no
        // binding shadows the name, which is the original's order.
        if slot == '' {
            if FN_SIG[name] != null {
                if FN_SIG[name] != '' {
                    Val fv = cgVal(`@${name}`, 'ptr', 'func')
                    fv.ety = FN_SIG[name]
                    return fv
                }
            }
        }
        // claude.md #39/#95: the canvas's CURRENT size, read from the
        // runtime rather than folded -- `on resize` can change it after
        // startup. A bare identifier, not a call, so it cannot go
        // through the builtin dispatch. It deliberately does not open a
        // window: the canvas has a size whether or not it is on screen,
        // and forcing one here would defeat headless rendering for the
        // very common case of asking how big the canvas is before
        // drawing into it.
        if name == 'clientWidth' || name == 'clientHeight' {
            if slot == '' {
                CG_USES_GRAPHICS_CODE = true
                text cfn2 = 'festina_client_width'
                if name == 'clientHeight' { cfn2 = 'festina_client_height' }
                text cout2 = cgTmp()
                cgOut(`  ${cout2} = call i64 @${cfn2}()`)
                return cgVal(cout2, 'i64', 'int')
            }
        }
        if slot == '' || cgLtyOf(fty) == '' {
            cgUnported(`read of ${name}`)
            return none
        }
        text lty = cgLtyOf(fty)
        text t = cgTmp()
        cgOut(`  ${t} = load ${lty}, ptr ${slot}`)
        if fty == 'struct' { return cgStructVal(t, cgSnameOf(name)) }
        if fty == 'table' { return cgTableVal(t, cgSnameOf(name)) }
        if fty == 'enum' {
            Val ev = cgVal(t, 'ptr', 'enum')
            ev.sname = cgSnameOf(name)
            return ev
        }
        if fty == 'arr' {
            Val av3 = cgArrVal(t, cgEtyOf(name))
            av3.isAmor = cgAmorOf(name)
            return av3
        }
        if fty == 'map' { return cgMapVal(t, cgEtyOf(name)) }
        if fty == 'func' { return cgFuncVal(t, cgEtyOf(name)) }
        return cgVal(t, lty, fty)
    }

    // claude.md #67: a /pattern/flags literal compiles to the same
    // automaton every time this line is reached, so the compilation is
    // cached in a private global filled on first arrival. The cached
    // value is also MARKED, because `free` on a binding aliasing it
    // must not free something every later execution of this line
    // shares -- the value carries the answer, so festina_regex_free
    // can no-op on it.
    //
    // Deliberately NOT extended to `regex(p, f)`: there the pattern is
    // an arbitrary runtime expression, so the same site can
    // legitimately see a different one each time, and caching by site
    // would silently keep serving the first pattern forever.
    if e.kind == 'RegexLit' { return cgRegexLit(e) }

    // claude.md #142: an arrow function is an ordinary function under a
    // synthesized name, emitted WHERE ITS EXPRESSION IS REACHED rather
    // than hoisted -- it has no name a forward reference could spell,
    // so it only needs to exist by the time this expression does. The
    // name was fixed during semantic analysis and travels on the node,
    // so both stages emit the same function rather than each deriving
    // a name from a counter of its own.
    //
    // This is what makes cgFunc re-entrant a requirement rather than a
    // nicety: the call below happens in the middle of the enclosing
    // body, whose buffer, locals and live list are all still in use.
    if e.kind == 'ArrowFuncExpr' { return cgArrowFunc(e) }

    if e.kind == 'BinOp' { return cgBinOp(e) }
    if e.kind == 'LogicalOp' { return cgLogical(e) }
    if e.kind == 'UnaryOp' { return cgUnary(e) }
    if e.kind == 'Ternary' { return cgTernary(e) }
    if e.kind == 'Member' { return cgMemberAccess(e) }
    if e.kind == 'Call' { return cgCall(e, true) }
    if e.kind == 'TemplateLit' { return cgTemplate(e) }

    cgUnported(`expression ${e.kind}`)
    return none
}

Val func cgRegexLit(e:Node) {
    text cache = `@.regex.cache.${CG_REGEX_CACHES}`
    CG_REGEX_CACHES = CG_REGEX_CACHES + 1
    CG_EXTRA.push(`${cache} = private global ptr null`)

    text loaded = cgTmp()
    cgOut(`  ${loaded} = load ptr, ptr ${cache}`)
    text isNull = cgTmp()
    cgOut(`  ${isNull} = icmp eq ptr ${loaded}, null`)
    text compileL = cgLabel('regex.compile')
    text doneL = cgLabel('regex.done')
    cgOut(`  br i1 ${isNull}, label %${compileL}, label %${doneL}`)
    text loadPred = CG_BLOCK

    cgBlockLabel(compileL)
    text pat = cgStringConst(rawText(e, 'pattern'))
    text flg = cgStringConst(rawText(e, 'flags'))
    text compiled = cgTmp()
    cgOut(`  ${compiled} = call ptr @festina_regex_compile(ptr ${pat}, ptr ${flg})`)
    cgOut(`  call void @festina_regex_mark_cached(ptr ${compiled})`)
    cgOut(`  store ptr ${compiled}, ptr ${cache}`)
    text compilePred = CG_BLOCK
    cgOut(`  br label %${doneL}`)

    cgBlockLabel(doneL)
    text out = cgTmp()
    cgOut(`  ${out} = phi ptr [ ${loaded}, %${loadPred} ], [ ${compiled}, %${compilePred} ]`)
    // claude.md #118: a literal's compilation is FRESH for the purpose
    // of a store -- not because it was allocated here, but because it
    // is immortal, so retain and release are both no-ops on it and the
    // cheaper answer is the right one. It is deliberately NOT an
    // owning source for a RELEASE: the original keeps those two
    // predicates apart, and only a `regex(p, f)` CALL result is
    // released where it is used (cgFreeRegexTemp).
    Val rv = cgVal(out, 'ptr', 'regex')
    rv.fresh = true
    return rv
}

Val func cgBinOp(e:Node) {
    Val none
    Node ln = childOf(e, 'left')
    Node rn = childOf(e, 'right')
    Val l
    Val r

    // `x == null` takes its type from the OTHER side, which means the
    // other side has to be emitted first -- and for `null == x` that
    // reverses the order the two operands are evaluated in. Observable
    // whenever the non-null side has effects of its own, so it is the
    // original's order rather than left-to-right by default.
    //
    // `null == null` has no context on either side and stays
    // unresolved, exactly as in the original: an exceedingly rare
    // expression with no obvious meaning, left alone under claude.md
    // #54's ambiguity rule rather than guessed at.
    if rn.kind == 'NullLit' && ln.kind != 'NullLit' {
        l = cgExpr(ln)
        if CG_STUCK { return none }
        r = cgExprExpecting(rn, l.fty, '')
        if CG_STUCK { return none }
    } else if ln.kind == 'NullLit' && rn.kind != 'NullLit' {
        r = cgExpr(rn)
        if CG_STUCK { return none }
        l = cgExprExpecting(ln, r.fty, '')
        if CG_STUCK { return none }
    } else {
        l = cgExpr(ln)
        if CG_STUCK { return none }
        r = cgExpr(rn)
        if CG_STUCK { return none }
    }
    text op = rawText(e, 'op')

    // `text` has its own branch, ahead of everything numeric: `==`/`!=`
    // through festina_str_eq, `+` through festina_str_concat, and
    // nothing else.
    //
    // Both operands are freed here when they were freshly allocated,
    // and that placement is the point rather than a detail. Concat
    // COPIES from both operands and keeps neither, so the `a + b`
    // inside `a + b + c` is dead the moment the outer concat returns;
    // freeing at the eventual binding site instead would leak one
    // buffer per `+`. Equality is the same: a bool is not a text
    // reference, so `f() == g()` has no later owner for either result.
    // claude.md #256: an ascii on either side makes the OTHER side an
    // ascii too, before anything is compared or joined. A text literal
    // converts at compile time into an immortal .rodata constant, so
    // the common lexer comparison allocates nothing at all; a
    // non-literal text operand pays a real festina_ascii_from_text,
    // which is the honest cost of validating that it is representable.
    if l.fty == 'ascii' || r.fty == 'ascii' {
        if l.fty == 'text' {
            l = cgTextToAscii(ln, l)
            if CG_STUCK { return none }
        }
        if r.fty == 'text' {
            r = cgTextToAscii(rn, r)
            if CG_STUCK { return none }
        }
        if op == '==' || op == '!=' {
            text aeq = cgTmp()
            cgOut(`  ${aeq} = call i8 @festina_ascii_eq(ptr ${l.v}, ptr ${r.v})`)
            text ares2 = aeq
            if op == '!=' {
                text neg = cgTmp()
                cgOut(`  ${neg} = xor i8 ${aeq}, 1`)
                ares2 = neg
            }
            cgReleaseOwnedReceiver(ln, l)
            cgReleaseOwnedReceiver(rn, r)
            return cgVal(ares2, 'i8', 'bool')
        }
        if op == '+' {
            text acat = cgTmp()
            cgOut(`  ${acat} = call ptr @festina_ascii_concat(ptr ${l.v}, ptr ${r.v})`)
            cgReleaseOwnedReceiver(ln, l)
            cgReleaseOwnedReceiver(rn, r)
            Val acr = cgVal(acat, 'ptr', 'ascii')
            acr.fresh = true
            return acr
        }
        cgUnported(`operator ${op} between ascii values`)
        return none
    }
    if l.fty == 'text' || r.fty == 'text' {
        if l.fty != 'text' || r.fty != 'text' {
            cgUnported(`operator ${op} between ${l.fty} and ${r.fty}`)
            return none
        }
        if op == '==' || op == '!=' {
            text eq = cgTmp()
            // i8 straight out of festina_str_eq, which only ever
            // answers 0 or 1 -- already the final bool, no zext, unlike
            // the icmp path below.
            cgOut(`  ${eq} = call i8 @festina_str_eq(ptr ${l.v}, ptr ${r.v})`)
            text res = eq
            if op == '!=' {
                text neg = cgTmp()
                cgOut(`  ${neg} = xor i8 ${eq}, 1`)
                res = neg
            }
            cgFreeTextTemp(childOf(e, 'left'), l)
            cgFreeTextTemp(childOf(e, 'right'), r)
            return cgVal(res, 'i8', 'bool')
        }
        if op == '+' {
            text cat = cgTmp()
            cgOut(`  ${cat} = call ptr @festina_str_concat(ptr ${l.v}, ptr ${r.v})`)
            cgFreeTextTemp(childOf(e, 'left'), l)
            cgFreeTextTemp(childOf(e, 'right'), r)
            return cgVal(cat, 'ptr', 'text')
        }
        cgUnported(`operator ${op} on text`)
        return none
    }

    // A comparison against `null` is its own branch, and it differs
    // from the generic one twice over: `icmp ... ptr X, null` rather
    // than an i64 compare, and the two temps in the opposite order --
    // the comparison's own first, then the widening. `text == null`
    // never reaches here, because the text branch above claims it for
    // festina_str_eq.
    if op == '==' || op == '!=' {
        bool rNull = rn.kind == 'NullLit'
        bool lNull = ln.kind == 'NullLit'
        if rNull || lNull {
            text other = r.lty
            text value = r.v
            if rNull { other = l.lty  value = l.v }
            if other == 'ptr' {
                text cmp = cgTmp()
                text pred = 'eq'
                if op == '!=' { pred = 'ne' }
                cgOut(`  ${cmp} = icmp ${pred} ptr ${value}, null`)
                text out = cgTmp()
                cgOut(`  ${out} = zext i1 ${cmp} to i8`)
                return cgVal(out, 'i8', 'bool')
            }
        }
    }

    // Identity, for a value that IS a reference. The original compares
    // the two pointers as i64 rather than as ptr -- they go through the
    // ordinary integer comparison path, which never learns they were
    // pointers. Same answer, different text.
    if cgIsRefcounted(l.fty) || cgIsRefcounted(r.fty) {
        if op != '==' && op != '!=' {
            cgUnported(`operator ${op} on ${l.fty}`)
            return none
        }
        if cgIsRefcounted(l.fty) == false || cgIsRefcounted(r.fty) == false {
            cgUnported(`operator ${op} between ${l.fty} and ${r.fty}`)
            return none
        }
        text res = cgTmp()
        text cmp = cgTmp()
        text pred = 'eq'
        if op == '!=' { pred = 'ne' }
        // A reference compares as the POINTER it is. This used to
        // spell the comparison `i64`, faithfully reproducing the
        // original's own `icmp eq i64` against two `ptr` operands --
        // invalid LLVM that only the backend caught, naming neither the
        // expression nor the line.
        cgOut(`  ${cmp} = icmp ${pred} ptr ${l.v}, ${r.v}`)
        cgOut(`  ${res} = zext i1 ${cmp} to i8`)
        return cgVal(res, 'i8', 'bool')
    }


    // int/float mix: whichever side is int gets an sitofp, exactly as
    // though .toFloat() had been written on it (claude.md #143).
    if l.fty == 'int' && r.fty == 'float' {
        text c = cgTmp()
        cgOut(`  ${c} = sitofp i64 ${l.v} to double`)
        l = cgVal(c, 'double', 'float')
    }
    if l.fty == 'float' && r.fty == 'int' {
        text c = cgTmp()
        cgOut(`  ${c} = sitofp i64 ${r.v} to double`)
        r = cgVal(c, 'double', 'float')
    }
    bool useFloat = l.fty == 'float'

    // What each operator class actually accepts. Without this guard
    // `s + 'x'` on two `text` operands emitted `add i64` over two
    // POINTERS -- valid LLVM, catastrophically wrong, and a silent
    // difference rather than an honest "not ported yet". `text` now has
    // its own branch above; everything else pointer-backed (struct,
    // arr[T], map[T], blob, img, aud, regex, a table row) still reaches
    // here and is still refused, which is what keeps the next type
    // added an honest gap rather than wrong arithmetic.
    //
    // Equality admits bool as well as the numbers, which is what makes
    // `done == true` work -- the first version of this guard required
    // int/float on both sides and broke exactly that.
    bool isEquality = op == '==' || op == '!='
    bool lOk = l.fty == 'int' || l.fty == 'float'
    bool rOk = r.fty == 'int' || r.fty == 'float'
    if isEquality {
        if l.fty == 'bool' { lOk = true }
        if r.fty == 'bool' { rOk = true }
        // claude.md #91: a colour is a PACKED integer, so comparing two
        // of them is one integer compare -- which is most of the reason
        // it is packed. `c == null` arrives here too, its null already
        // resolved to colour's own -1 sentinel by the typed emission
        // above. Equality only: ordering two colours has no meaning
        // this language picks, so it stays refused by name.
        if l.fty == 'color' { lOk = true }
        if r.fty == 'color' { rOk = true }
    }
    if lOk == false {
        cgUnported(`operator ${op} on ${l.fty}`)
        return none
    }
    if rOk == false {
        cgUnported(`operator ${op} on ${r.fty}`)
        return none
    }

    if op == '/' || op == '%' {
        // claude.md #57: division or modulo by zero answers null rather
        // than trapping, and for int that has to be real control flow
        // -- sdiv/srem by zero is undefined at the hardware level, so
        // checking afterwards is too late and a `select` would still
        // execute the trapping instruction.
        //
        // claude.md #143: `/` always answers float, so two int operands
        // are BOTH converted first and the whole thing goes through the
        // float path.
        bool asFloat = useFloat
        if op == '/' { asFloat = true }
        text lv = l.v
        text rv = r.v
        if asFloat && useFloat == false {
            text lc = cgTmp()
            cgOut(`  ${lc} = sitofp i64 ${lv} to double`)
            text rc = cgTmp()
            cgOut(`  ${rc} = sitofp i64 ${rv} to double`)
            lv = lc
            rv = rc
        }
        return cgDivMod(op, lv, rv, asFloat)
    }

    // claude.md #327: the three binary bitwise operators are single
    // instructions with nothing to decide -- both operands are int by
    // §8.3, so there is no float form and no promotion to undo. Emitted
    // BEFORE the shared result temp below, because the original mints
    // its own there and the numbering is observable.
    if op == '&' || op == '|' || op == '^' {
        text bins = 'and'
        if op == '|' { bins = 'or' }
        if op == '^' { bins = 'xor' }
        text bout = cgTmp()
        cgOut(`  ${bout} = ${bins} i64 ${l.v}, ${r.v}`)
        return cgVal(bout, 'i64', 'int')
    }
    if op == '<<' || op == '>>' {
        return cgShift(op, l.v, r.v, rn)
    }

    // The result temp is taken BEFORE the comparison temp, which is
    // what festina/codegen.py does and therefore what the numbering
    // has to be: `out = self.tmp()` runs above the icmp branch.
    text out = cgTmp()

    if op == '+' || op == '-' || op == '*' {
        text ins = 'add'
        if op == '-' { ins = 'sub' }
        if op == '*' { ins = 'mul' }
        if useFloat {
            if op == '+' { ins = 'fadd' }
            if op == '-' { ins = 'fsub' }
            if op == '*' { ins = 'fmul' }
        }
        text ty = 'i64'
        if useFloat { ty = 'double' }
        cgOut(`  ${out} = ${ins} ${ty} ${l.v}, ${r.v}`)
        if useFloat { return cgVal(out, 'double', 'float') }
        return cgVal(out, 'i64', 'int')
    }

    if op == '<' || op == '>' || op == '<=' || op == '>=' || op == '==' || op == '!=' {
        text cmpName = 'icmp'
        text pred = ''
        if useFloat {
            cmpName = 'fcmp'
            if op == '<' { pred = 'olt' }
            if op == '>' { pred = 'ogt' }
            if op == '<=' { pred = 'ole' }
            if op == '>=' { pred = 'oge' }
            if op == '==' { pred = 'oeq' }
            if op == '!=' { pred = 'one' }
        } else {
            if op == '<' { pred = 'slt' }
            if op == '>' { pred = 'sgt' }
            if op == '<=' { pred = 'sle' }
            if op == '>=' { pred = 'sge' }
            if op == '==' { pred = 'eq' }
            if op == '!=' { pred = 'ne' }
        }
        text cmpOut = cgTmp()
        text ty = 'i64'
        if useFloat { ty = 'double' }
        if useFloat == false && l.fty == 'bool' { ty = 'i8' }
        // The same pointer rule as the identity branch above, for a
        // pointer-shaped type that is not reference counted and so
        // never reaches it.
        if useFloat == false && l.fty != 'bool' && cgLtyOf(l.fty) == 'ptr' { ty = 'ptr' }
        cgOut(`  ${cmpOut} = ${cmpName} ${pred} ${ty} ${l.v}, ${r.v}`)
        cgOut(`  ${out} = zext i1 ${cmpOut} to i8`)
        return cgVal(out, 'i8', 'bool')
    }

    cgUnported(`operator ${op}`)
    return none
}

// `test ? cons : alt`, as two real blocks joined by a phi. Each arm's
// value is computed INSIDE its own block, which is what makes the
// short-circuit real rather than decorative.
// The address of a struct field: evaluate the object, then GEP to the
// field's own index. Answers an empty `v` when the shape is not one
// this understands, having already reported why.
//
// The local here is `fp`, not the obvious `at`: bootstrap/parser.f
// exports `bool func at(kind:text)`, and a local that shadows a
// function name passes semantic analysis but resolves to the FUNCTION
// inside a template, so `${at}` failed the whole compile with
// `cannot interpolate a value of type func[text]:bool` and no line
// number. Recorded in todo.md -- the shadowing itself is legal and
// should either resolve to the local everywhere or be rejected at the
// declaration, not at an unrelated interpolation.
Val func cgFieldPtr(e:Node) {
    Val none
    if e.fields.length > 0 {
        if fieldOf(e, 'computed').raw == 'true' {
            cgUnported('computed member access')
            return none
        }
    }
    CG_FIELD_DIRECT = false
    // claude.md #333: the base is a receiver. Saved and restored rather
    // than set and cleared, because a receiver's own base is a receiver
    // too and `a.b.c` nests -- by the time cgLoadFieldValue runs for
    // THIS link the flag is back to whatever the caller's context was,
    // which is exactly the question "is this link itself a receiver".
    bool savedRecv = CG_RECV_CTX
    CG_RECV_CTX = true
    Val obj = cgExpr(childOf(e, 'obj'))
    CG_RECV_CTX = savedRecv
    if CG_STUCK { return none }
    // claude.md #92: img.width / img.height -- a runtime CALL rather
    // than a field read, because an img is a pointer to a box whose
    // Cairo surface owns the real dimensions, and resize() replaces
    // that surface underneath it. Caching them anywhere would go stale.
    if obj.fty == 'img' {
        text prop = rawText(e, 'prop')
        if prop == 'width' || prop == 'height' {
            CG_USES_GRAPHICS_CODE = true
            text wfn = 'festina_image_width'
            if prop == 'height' { wfn = 'festina_image_height' }
            text wout = cgTmp()
            cgOut(`  ${wout} = call i64 @${wfn}(ptr ${obj.v})`)
            // claude.md #119: the int is independent of the image, so
            // an owning receiver -- `sheet.clip(...).width` -- is
            // released here rather than leaked.
            cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
            CG_FIELD_DIRECT = true
            return cgVal(wout, 'i64', 'int')
        }
    }
    // claude.md #162: a parsed URL's components. Each is a small
    // dedicated accessor over the value parseURL built, not a field
    // this compiler laid out -- the same "the real value lives behind
    // the handle" shape img.width has.
    //
    // Every one of them hands back something genuinely FRESH: an owned
    // text copy, or -- searchParams -- a map reference already retained
    // on the way out. That is what `fresh` records, and without it a
    // text result would be copied a second time and a searchParams read
    // would leak one reference per use.
    if obj.fty == 'url' {
        text uprop = rawText(e, 'prop')
        text ufn = ''
        if uprop == 'hash' { ufn = 'festina_url_hash' }
        if uprop == 'hostname' { ufn = 'festina_url_hostname' }
        if uprop == 'password' { ufn = 'festina_url_password' }
        if uprop == 'pathname' { ufn = 'festina_url_pathname' }
        if uprop == 'protocol' { ufn = 'festina_url_protocol' }
        if uprop == 'username' { ufn = 'festina_url_username' }
        if uprop == 'port' {
            text upv = cgTmp()
            cgOut(`  ${upv} = call i64 @festina_url_port(ptr ${obj.v})`)
            cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
            CG_FIELD_DIRECT = true
            return cgVal(upv, 'i64', 'int')
        }
        if uprop == 'searchParams' {
            text usp = cgTmp()
            cgOut(`  ${usp} = call ptr @festina_url_search_params(ptr ${obj.v})`)
            cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
            CG_FIELD_DIRECT = true
            Val spv = cgMapVal(usp, 'text')
            spv.fresh = true
            return spv
        }
        if ufn == '' {
            cgUnported(`member access on url`)
            return none
        }
        text uout2 = cgTmp()
        cgOut(`  ${uout2} = call ptr @${ufn}(ptr ${obj.v})`)
        cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
        CG_FIELD_DIRECT = true
        Val utv = cgVal(uout2, 'ptr', 'text')
        utv.fresh = true
        return utv
    }
    // claude.md #151/#162: an http value's own url, method, code,
    // headers and callback. Same shape as the URL accessors above --
    // and the same freshness, for the same reason: headers is the SAME
    // live map every read, retained on the way out, so treating it as
    // an ordinary aliasing field read would leak a reference each time.
    if obj.fty == 'http' {
        text hprop = rawText(e, 'prop')
        CG_USES_HTTP = true
        if hprop == 'url' || hprop == 'method' {
            text hfn = 'festina_http_url'
            if hprop == 'method' { hfn = 'festina_http_method' }
            text hout = cgTmp()
            cgOut(`  ${hout} = call ptr @${hfn}(ptr ${obj.v})`)
            cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
            CG_FIELD_DIRECT = true
            Val htv = cgVal(hout, 'ptr', 'text')
            htv.fresh = true
            return htv
        }
        if hprop == 'code' {
            text hcv = cgTmp()
            cgOut(`  ${hcv} = call i64 @festina_http_code(ptr ${obj.v})`)
            cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
            CG_FIELD_DIRECT = true
            return cgVal(hcv, 'i64', 'int')
        }
        if hprop == 'headers' {
            text hhv = cgTmp()
            cgOut(`  ${hhv} = call ptr @festina_http_headers(ptr ${obj.v})`)
            cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
            CG_FIELD_DIRECT = true
            Val hmv = cgMapVal(hhv, 'text')
            hmv.fresh = true
            return hmv
        }
        cgUnported(`member access on http`)
        return none
    }
    // claude.md #216: `worker.main` -- whether the thread a handler was
    // sent from is main itself. A runtime call, like img.width above
    // and for the same reason: there is no field here to read, only a
    // question the runtime can answer about a handle. A thread value is
    // a bare, non-refcounted pointer, so the receiver release below is
    // a no-op -- emitted anyway, because every other field branch here
    // does and a silent omission is the harder thing to check.
    if obj.fty == 'thread' {
        text tprop = rawText(e, 'prop')
        if tprop == 'main' {
            text mout = cgTmp()
            cgOut(`  ${mout} = call i8 @festina_thread_is_main(ptr ${obj.v})`)
            cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
            CG_FIELD_DIRECT = true
            return cgVal(mout, 'i8', 'bool')
        }
        cgUnported(`member access on thread`)
        return none
    }
    // A ROW's columns are flat 8-byte cells the runtime laid out, so
    // the address is plain byte arithmetic rather than a typed
    // getelementptr into a named struct -- there is no LLVM type here
    // to index into.
    if obj.fty == 'table' {
        text ckey = `${obj.sname}.${rawText(e, 'prop')}`
        if TB_FTY[ckey] == null {
            cgUnported(`column ${rawText(e, 'prop')} of ${obj.sname}`)
            return none
        }
        text cfty = TB_FTY[ckey]
        if cgLtyOf(cfty) == '' {
            cgUnported(`column of type ${cfty}`)
            return none
        }
        int coff = TB_IDX[ckey] * 8
        text cfp = cgTmp()
        cgOut(`  ${cfp} = getelementptr i8, ptr ${obj.v}, i64 ${coff}`)
        Val cr = cgVal(cfp, cgLtyOf(cfty), cfty)
        CG_FIELD_BASE = obj
        return cr
    }
    // claude.md #176: an enum's own field access has a runtime tag
    // check in front of it, which is the whole reason it is not an
    // ordinary struct field read.
    if obj.fty == 'enum' { return cgEnumFieldPtr(e, obj) }
    if obj.fty != 'struct' {
        cgUnported(`member access on ${obj.fty}`)
        return none
    }
    text key = `${obj.sname}.${rawText(e, 'prop')}`
    if SF_LTY[key] == null {
        cgUnported(`field ${rawText(e, 'prop')} of ${obj.sname}`)
        return none
    }
    text fp = cgTmp()
    cgOut(`  ${fp} = getelementptr %struct.${obj.sname}, ptr ${obj.v}, i32 0, i32 ${SF_IDX[key]}`)
    Val r = cgVal(fp, SF_LTY[key], SF_FTY[key])
    if SF_FTY[key] == 'struct' || SF_FTY[key] == 'enum' { r.sname = SF_SNAME[key] }
    if SF_ETY[key] != null { r.ety = SF_ETY[key] }
    if SF_AMOR[key] != null { r.isAmor = true }
    if SF_WEAK[key] != null { r.isWeak = true }
    // The base travels with the pointer, because a READ through a base
    // this expression owns has to mint the field's own ownership
    // before that base is released -- see cgMemberRead. A WRITE uses
    // the pointer and nothing else.
    CG_FIELD_BASE = obj
    return r
}

// The LLVM payload type behind a managed field, which is what the
// auto-vivify path calloc's. Derivable from the field type rather than
// recorded: an `amor arr[T]` field has no managed field type at all
// (cgManagedFty answers '' for it), so `arr` here is always the one
// plain %struct._FestinaArray shape and there is no amortized variant
// to confuse it with.
text func cgFieldPayload(fp:Val) {
    if fp.fty == 'struct' { return `%struct.${fp.sname}` }
    // claude.md #174: the wider header when the field is an amortized
    // array. Vivifying the plain one would leave every later push
    // writing a capacity field that is not there.
    if fp.fty == 'arr' && fp.isAmor { return '%struct._FestinaAmorArray' }
    if fp.fty == 'arr' { return '%struct._FestinaArray' }
    if fp.fty == 'map' { return '%struct._FestinaMap' }
    return ''
}

// Loads one field, giving a struct/arr[T]/map[T]-typed one real storage
// the first time it is reached.
//
// claude.md #97: those three field types start as a null pointer --
// calloc/zeroinitializer gives them no value of their own, unlike an
// int field whose zero IS 0. So the storage is created on first use,
// stored back through the same slot so every later read sees the same
// one, and the two paths join in a phi.
//
// Every struct here is untagged. A tagged one -- a member of a
// pure-struct enum, claude.md #176 -- needs a wider {tag, refcount}
// header, and this emits the plain one; that is safe only because an
// EnumDecl is itself unported, so no program reaching here has an enum
// at all. Porting enums means porting the tagged header with them.
Val func cgLoadFieldValue(fp:Val) {
    // claude.md #332: the slot holds the weak BLOCK, not the object, so
    // the read is a load plus an upgrade -- and deliberately not the
    // auto-vivify path below. Creating a value here would create one
    // nothing owns, freed at once and read back as null anyway;
    // specification.md 8.9.2 names this as its one exception.
    if fp.isWeak {
        text wblk = cgTmp()
        cgOut(`  ${wblk} = load ptr, ptr ${fp.v}`)
        text wout = cgTmp()
        cgOut(`  ${wout} = call ptr @festina_weak_get(ptr ${wblk})`)
        Val wv = cgVal(wout, 'ptr', fp.fty)
        wv.sname = fp.sname
        wv.ety = fp.ety
        return wv
    }
    // claude.md #333: a terminal read of a STRUCT-typed field answers
    // what the field holds. Creating the value here is what made such a
    // field impossible to observe absent -- the question created its
    // own answer, so `node.next != null` was true for every node in a
    // list, `x.field = null` could not be read back, and `cur =
    // cur.next` walked an endlessly self-extending list.
    //
    // AFTER the weak branch above, deliberately: a weak field is
    // struct-typed too, and reaching this first turns its read into a
    // plain load of the control block rather than an upgrade through
    // it -- a pointer to the wrong thing entirely.
    //
    // Struct only. An arr[T]/map[T] field's zero value is a real empty
    // container rather than an absent one, and a null array is worse
    // than an empty one: `.length` on it reads past the null page
    // instead of faulting.
    if CG_RECV_CTX == false {
        if fp.fty == 'struct' {
            text sread = cgTmp()
            cgOut(`  ${sread} = load ptr, ptr ${fp.v}`)
            // fp.fty, not a hardcoded 'struct'. Only a struct reaches
            // this branch today, so the two are the same -- but the
            // original returns the field's own type here, and a copy
            // that agrees only by never being asked is the kind of
            // divergence a differential test cannot see. It also made
            // the canary for this rule report a type confusion instead
            // of the mechanism.
            Val sv = cgVal(sread, 'ptr', fp.fty)
            sv.sname = fp.sname
            sv.ety = fp.ety
            if fp.isAmor { sv.isAmor = true }
            return sv
        }
    }
    text payload = cgFieldPayload(fp)
    if payload == '' {
        text plain = cgTmp()
        cgOut(`  ${plain} = load ${fp.lty}, ptr ${fp.v}`)
        Val pv3 = cgVal(plain, fp.lty, fp.fty)
        // claude.md #141: a `func` field's SIGNATURE travels in the
        // element-type slot and has to survive the load -- a call
        // through the field has nothing else to spell its argument and
        // return types with.
        pv3.ety = fp.ety
        pv3.sname = fp.sname
        return pv3
    }


    text loaded = cgTmp()
    cgOut(`  ${loaded} = load ptr, ptr ${fp.v}`)
    text isNull = cgTmp()
    cgOut(`  ${isNull} = icmp eq ptr ${loaded}, null`)
    text makeL = cgLabel('field.make')
    text doneL = cgLabel('field.done')
    cgOut(`  br i1 ${isNull}, label %${makeL}, label %${doneL}`)
    text loadPred = CG_BLOCK

    cgBlockLabel(makeL)
    text made = cgFreshHeader(payload)
    cgOut(`  store ptr ${made}, ptr ${fp.v}`)
    text makePred = CG_BLOCK
    cgOut(`  br label %${doneL}`)

    cgBlockLabel(doneL)
    text out = cgTmp()
    cgOut(`  ${out} = phi ptr [ ${loaded}, %${loadPred} ], [ ${made}, %${makePred} ]`)
    if fp.fty == 'struct' { return cgStructVal(out, fp.sname) }
    if fp.fty == 'arr' {
        Val fav = cgArrVal(out, fp.ety)
        fav.isAmor = fp.isAmor
        return fav
    }
    if fp.fty == 'map' { return cgMapVal(out, fp.ety) }
    return cgVal(out, 'ptr', fp.fty)
}

// `[a, b, c]` -- a fresh header, then a malloc'd data buffer.
//
// **Every element is evaluated BEFORE the header is allocated**, not
// interleaved with the stores. Read off the original's output rather
// than assumed, and it is the kind of ordering that changes every temp
// number downstream without changing what the program does.
//
// An empty literal is its own shape: length 0 and a bare `malloc(0)`,
// with no element-size computation at all -- there is nothing to
// multiply.
//
// Scalar element types only. A refcounted or text element needs its own
// retain-or-copy per slot, which is a different piece of work.
//
// `header` is claude.md #81: a non-escaping local declared directly
// from a literal knows its own element count right here, so its buffer
// size is known too and the header can be built straight into the
// frame slot the declaration already allocated. '' means "allocate a
// fresh heap one", which is every other position a literal can appear
// in.
// claude.md #174: what the five growable operations pass as their
// capacity argument. An amortized array hands over the ADDRESS of its
// own capacity field, so the resize can double in place; a plain one
// passes null, which the same resize reads as "make it exactly this
// long" -- the behaviour it always had. One helper rather than the
// same GEP at five call sites, because five copies is five chances for
// one to drift.
text func cgArrayCapacityArg(obj:Val) {
    if obj.isAmor == false { return 'null' }
    text capP = cgTmp()
    cgOut(`  ${capP} = getelementptr %struct._FestinaAmorArray, ptr ${obj.v}, i32 0, i32 2`)
    return capP
}

Val func cgArrayLit(e:Node, ety:text, header:text, wantsAmor:bool) {
    Val none
    if ety == '' || cgElemLty(ety) == '' {
        cgUnported('array literal of a non-scalar type')
        return none
    }
    if cgStorableRefcounted('arr', ety) == false {
        cgUnported(`array literal of ${ety}`)
        return none
    }
    text elemLty = cgElemLty(ety)
    arr[Node] elems = listOf(e, 'elements')

    arr[text] vals = []
    arr[int] owned = []
    int i = 0
    while i < elems.length {
        Val v = cgExprExpectingElem(elems[i], ety)
        if CG_STUCK { return none }
        if cgValIsElem(v, ety) == false {
            cgUnported(`array literal element of type ${v.fty} in an array of ${ety}`)
            return none
        }
        vals.push(v.v)
        bool isOwning = cgOwnsText(elems[i], v)
        if cgElemIsRefcounted(ety) { isOwning = cgIsOwningRefcountedSource(elems[i]) }
        // Freshness is a property of the VALUE, not only of the
        // expression. `arr[blob] fs = ['path.txt']` has a string
        // literal for a node -- which owns nothing -- and a value the
        // coercion just minted, which owns everything. Only mattered
        // once handle elements reached this path at all: a struct
        // element is never produced by a coercion, so the node alone
        // was a complete answer for as long as structs were the only
        // refcounted element type here.
        if v.fresh { isOwning = true }
        if isOwning { owned.push(1) } else { owned.push(0) }
        i++
    }

    // claude.md #174: the amortized header, when that is what this
    // literal is initializing. The literal itself has no spelling of
    // its own for the difference -- `[...]` either way -- so the
    // expected type is the only thing that can say.
    text hdrTy = '%struct._FestinaArray'
    if wantsAmor { hdrTy = '%struct._FestinaAmorArray' }
    text into = header
    if into == '' { into = cgFreshHeader(hdrTy) }
    text lenP = cgTmp()
    cgOut(`  ${lenP} = getelementptr ${hdrTy}, ptr ${into}, i32 0, i32 0`)
    cgOut(`  store i64 ${elems.length}, ptr ${lenP}`)

    text total = '0'
    if elems.length > 0 {
        text sz = cgTmp()
        cgOut(`  ${sz} = getelementptr ${elemLty}, ptr null, i64 1`)
        text szi = cgTmp()
        cgOut(`  ${szi} = ptrtoint ptr ${sz} to i64`)
        text mul = cgTmp()
        cgOut(`  ${mul} = mul i64 ${szi}, ${elems.length}`)
        total = mul
    }
    text data = cgTmp()
    cgOut(`  ${data} = call ptr @malloc(i64 ${total})`)

    int k = 0
    while k < vals.length {
        text slot = cgTmp()
        cgOut(`  ${slot} = getelementptr ${elemLty}, ptr ${data}, i64 ${k}`)
        text v = vals[k]
        // claude.md #83: a text element is COPIED into its slot unless
        // the expression already owns a buffer nothing else holds, and
        // a refcounted one takes its own reference on the same terms.
        // No release-old here, unlike `xs[i] = v` on a built array:
        // this buffer is fresh malloc'd memory, so every slot is
        // written exactly once and there is no stale value to reclaim.
        // Through the ELEMENT predicate, not a struct-name lookup: a
        // handle (img/aud/blob/regex/ascii) and a table ROW hold a
        // whole reference exactly as a struct element does, and the
        // narrower test silently skipped the retain for every one of
        // them. An `arr[img]` built from two aliased bindings is the
        // shape that found it -- the array and the bindings shared one
        // reference, so whichever was released first left the other
        // dangling.
        if cgElemIsRefcounted(ety) {
            if owned[k] == 0 { cgOut(`  call void @festina_retain(ptr ${v})`) }
        } else if ety == 'text' && owned[k] == 0 {
            text o = cgTmp()
            cgOut(`  ${o} = call ptr @festina_text_own(ptr ${v})`)
            v = o
        }
        cgOut(`  store ${elemLty} ${v}, ptr ${slot}`)
        k++
    }

    text dataP = cgTmp()
    cgOut(`  ${dataP} = getelementptr ${hdrTy}, ptr ${into}, i32 0, i32 1`)
    cgOut(`  store ptr ${data}, ptr ${dataP}`)
    if wantsAmor {
        // claude.md #174: this buffer was malloc'd for EXACTLY the
        // elements written, with no slack -- so capacity starts at
        // exactly that, and the next push grows from a real number
        // rather than from a zero claiming room the buffer does not
        // have.
        text capP = cgTmp()
        cgOut(`  ${capP} = getelementptr ${hdrTy}, ptr ${into}, i32 0, i32 2`)
        cgOut(`  store i64 ${elems.length}, ptr ${capP}`)
    }
    Val lv2 = cgArrVal(into, ety)
    lv2.isAmor = wantsAmor
    return lv2
}

// specification.md §8.9.4: `Person p = {'name': 'a', 'age': 3}`.
//
// A fresh instance plus one store per NAMED field, and nothing else.
// Two things it does not do, both of them consequences of the value
// being brand new rather than shortcuts:
//
//   - **No old value is released.** cgFreshHeader hands back calloc'd
//     storage, so every field starts null, and semantic.f rejects a
//     literal naming the same field twice -- so no slot here can
//     already own something. The load-store-release dance cgAssign's
//     own field path performs exists for slots that can.
//   - **An omitted field costs no code at all.** Zero IS the zero
//     value (§8.9.2), which the calloc already wrote. That is what
//     makes `Person bare = {}` one call and no stores.
//
// The per-field ownership rules are cgAssign's, unchanged: a
// refcounted field retains unless the value arrived fresh, and a text
// field COPIES (claude.md #83), so the field holds a buffer it can
// free outright rather than one shared with a local.
//
// Field names are not re-validated beyond the table lookup: semantic.f
// has already checked every key names a real field of this struct.
Val func cgStructLit(e:Node, sname:text) {
    Val none
    if SF_NAMES[sname] == null {
        cgUnported(`struct literal of ${sname}`)
        return none
    }
    // claude.md #176: the widened header when this struct is a member
    // of a pure-struct enum. Getting it wrong here is #267's own
    // record of what happens: the struct comes out untagged, crashes
    // the moment it is used as its enum, and its release frees
    // payload-8 where the tagged layout allocated from payload-16.
    text into = cgFreshHeaderTagged(`%struct.${sname}`, cgStructTag(sname))
    arr[Node] entries = listOf(e, 'entries')
    int i = 0
    while i < entries.length {
        Node k = childOf(entries[i], 'a')
        if k == null || k.kind != 'StringLit' {
            cgUnported('struct literal key that is not a name')
            return none
        }
        text fname = rawText(k, 'value')
        text fk = `${sname}.${fname}`
        if SF_LTY[fk] == null {
            cgUnported(`field ${fname} of ${sname}`)
            return none
        }
        text ffty = SF_FTY[fk]
        // One slot, two meanings, exactly as cgRelKeyVal reads it: a
        // struct field carries its own type NAME, a container field
        // its element type.
        text fkey = ''
        if SF_ETY[fk] != null { fkey = SF_ETY[fk] }
        if ffty == 'struct' { fkey = SF_SNAME[fk] }
        Node vnode = childOf(entries[i], 'b')
        Val v = cgExprExpecting(vnode, ffty, fkey)
        if CG_STUCK { return none }
        text stored = v.v
        if cgIsRefcounted(ffty) {
            // The FRESHNESS test rather than the bare owning-source
            // one, for claude.md #118's reason: a text initializer
            // coerced into a blob/img/aud field is already a fresh
            // handle cgExprExpecting's own load minted, and retaining
            // it again would leak it.
            bool owning = cgIsOwningRefcountedSource(vnode)
            if v.fresh { owning = true }
            if owning == false {
                cgOut(`  call void @festina_retain(ptr ${stored})`)
            }
        } else if ffty == 'text' {
            if cgOwnsText(vnode, v) == false {
                text owned = cgTmp()
                cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${stored})`)
                stored = owned
            }
        }
        text slot = cgTmp()
        cgOut(`  ${slot} = getelementptr %struct.${sname}, ptr ${into}, i32 0, i32 ${SF_IDX[fk]}`)
        cgOut(`  store ${SF_LTY[fk]} ${stored}, ptr ${slot}`)
        i++
    }
    return cgStructVal(into, sname)
}

// An expression in a position whose type is already known, which is
// what festina/codegen.py's own _emit_value_for is for. Only an array
// literal actually needs it -- `[]` and `[1, 2]` carry no element type
// of their own, so a bare cgExpr could not know what to emit -- but
// routing every typed position through one function is what keeps the
// two from drifting.
// claude.md #174: whether the position cgExprExpecting is about to
// emit into wants an AMORTIZED array. It rides beside the (fty, ety)
// pair rather than inside it because it is a property of the
// DECLARATION and of nothing else -- `arr` is the same fty and `T` the
// same element type either way -- and because only one of
// cgExprExpecting's branches ever asks. Consumed one-shot, so every
// nested emission inside that branch sees its own answer rather than
// inheriting this one.
bool CG_EXPECT_AMOR = false

Val func cgExprExpecting(e:Node, fty:text, ety:text) {
    bool wantsAmor = CG_EXPECT_AMOR
    CG_EXPECT_AMOR = false
    // `null` has no type of its own, so it can only be emitted where
    // one is already known. Each Festina type spells its own null
    // differently -- i64's minimum, a NaN, 2 for a bool, the LLVM null
    // pointer for everything else -- and cgNullValue is the single
    // place that decides which.
    if e.kind == 'NullLit' {
        // No type in reach either (an argument to a function whose
        // signature this port has not registered, say): the untyped
        // `null` pointer, which is what the original answers too.
        if cgLtyOf(fty) == '' { return cgExpr(e) }
        return cgVal(cgNullValue(fty), cgLtyOf(fty), fty)
    }
    if e.kind == 'ArrayLit' {
        if fty != 'arr' {
            Val none
            cgUnported(`array literal in a ${fty} position`)
            return none
        }
        // The expected type is the only thing that can say whether
        // this literal builds an amortized header: `[...]` is the same
        // spelling either way.
        return cgArrayLit(e, ety, '', wantsAmor)
    }
    // claude.md #32-34: a `sqlite()` whose rows are COLLECTED, which
    // only the destination's declared type can say. Placed here beside
    // the literal cases for the same reason they are here: the
    // expression's own shape is not enough to emit it.
    if e.kind == 'Call' {
        if fty == 'arr' {
            // claude.md #112: the same collection into a STRUCT rather
            // than a row -- which is what gives an aliased or computed
            // column a declared landing spot.
            if SF_NAMES[ety] != null {
                Node ssc = childOf(e, 'callee')
                if ssc != null {
                    if ssc.kind == 'Identifier' {
                        if rawText(ssc, 'name') == 'sqlite' {
                            return cgSqliteCollectStruct(e, ety)
                        }
                    }
                }
            }
            if TBL_COLS[ety] != null {
                Node scal = childOf(e, 'callee')
                if scal != null {
                    if scal.kind == 'Identifier' {
                        if rawText(scal, 'name') == 'sqlite' {
                            return cgSqliteCollect(e, ety)
                        }
                    }
                }
            }
        }
    }
    if e.kind == 'MapLit' {
        // §8.9.4: a struct literal, checked BEFORE the map path,
        // because a map literal wants one value type across every
        // entry and a struct's field set generally cannot supply one.
        // The two share the `{...}` spelling and are told apart only
        // by the type this position already expects -- which is why
        // every struct literal in the language reaches code through
        // here and nowhere else.
        if fty == 'struct' { return cgStructLit(e, ety) }
        // claude.md #162: `http x = {...}`, checked here for the same
        // reason the struct literal above is -- a map literal wants one
        // value type across every entry, and an http literal's keys are
        // a text, an int, a map and a body all at once.
        if fty == 'http' { return cgHttpLit(e) }
        if fty != 'map' {
            Val none
            cgUnported(`map literal in a ${fty} position`)
            return none
        }
        return cgMapLit(e, ety, '')
    }
    // claude.md #91: a font literal resolves to a pointer to its own
    // static record, on exactly the colour rule below -- from a
    // literal, so the compiler resolves it once, with no runtime
    // resolver to fall back on.
    if fty == 'font' {
        if e.kind == 'StringLit' {
            return cgVal(cgFontConst(rawText(e, 'value')), 'ptr', 'font')
        }
    }
    // claude.md #91: a colour must come from a LITERAL, so the
    // compiler resolves it once -- and there is deliberately no runtime
    // resolver to fall back on, which is why anything else in a colour
    // position is an error rather than a deferred lookup. Placed before
    // the expression is emitted at all, because a literal here produces
    // no code: it IS the packed integer.
    if fty == 'color' {
        if e.kind == 'StringLit' {
            text packed = cgColorValue(rawText(e, 'value'))
            if packed == '' {
                cgUnported(`colour literal ${rawText(e, 'value')}`)
                Val none2
                return none2
            }
            return cgVal(packed, 'i64', 'color')
        }
        if e.kind == 'NullLit' {
            // `null` is not a text literal to resolve: it is colour's
            // own 'none' sentinel, the same value an unassigned colour
            // already reads as.
            return cgVal('-1', 'i64', 'color')
        }
    }
    Val v = cgExpr(e)
    if CG_STUCK { return v }
    // claude.md #109: a text in a blob position OPENS it. The handle
    // is fresh -- the count starts at 1 -- so nothing retains it, and
    // the path text is freed here if the expression allocated it.
    if fty == 'blob' && v.fty == 'text' {
        text out = cgTmp()
        cgOut(`  ${out} = call ptr @festina_blob_open(ptr ${v.v})`)
        cgFreeTextTemp(e, v)
        Val opened = cgVal(out, 'ptr', 'blob')
        // The handle is a fresh +1 however the SOURCE expression
        // reads: `blob b = 'path'` has a string literal for a node,
        // which owns nothing, and a value that owns everything. That
        // is the one place the node and the value disagree, so the
        // answer travels with the value.
        opened.fresh = true
        return opened
    }
    // claude.md #118: a text in an img position LOADS it, exactly as a
    // text in a blob position opens one -- and the handle is fresh for
    // the same reason, so nothing retains it and the path is freed
    // here if this expression allocated it. Loading needs no window:
    // decoding a PNG is Cairo's own in-memory decoder, which is why
    // this sets the CODE flag and not the one that opens a canvas.
    if fty == 'img' && v.fty == 'text' {
        CG_USES_GRAPHICS_CODE = true
        // runtime.md: through the Festina decoders first, falling back
        // to the C loader on the null they answer for anything they
        // decline -- see festina/codegen.py's _emit_image_load. Two
        // straight calls, unconditionally, which is exactly why this
        // side can match it without knowing what a component is.
        text idec = cgTmp()
        text iout = cgTmp()
        cgOut(`  ${idec} = call ptr @festinaDecodeImage(ptr ${v.v})`)
        cgOut(`  ${iout} = call ptr @festina_load_image_via(ptr ${idec}, ptr ${v.v})`)
        cgFreeTextTemp(e, v)
        Val loaded = cgVal(iout, 'ptr', 'img')
        loaded.fresh = true
        return loaded
    }
    if fty == 'aud' && v.fty == 'text' {
        CG_USES_AUDIO = true
        text aout3 = cgTmp()
        cgOut(`  ${aout3} = call ptr @festina_load_audio(ptr ${v.v})`)
        cgFreeTextTemp(e, v)
        Val loadedA = cgVal(aout3, 'ptr', 'aud')
        loadedA.fresh = true
        return loadedA
    }
    // claude.md #256: a text in an ascii position. A LITERAL is folded
    // into .rodata with its own inline header and needs no call at
    // all; anything else is a real runtime conversion that validates
    // and answers null for non-ascii input, the way toInt() answers
    // null for unparseable text.
    if fty == 'ascii' && v.fty == 'text' {
        if e.kind == 'StringLit' {
            return cgVal(cgAsciiConst(rawText(e, 'value')), 'ptr', 'ascii')
        }
        text aout = cgTmp()
        cgOut(`  ${aout} = call ptr @festina_ascii_from_text(ptr ${v.v})`)
        cgFreeTextTemp(e, v)
        Val made = cgVal(aout, 'ptr', 'ascii')
        made.fresh = true
        return made
    }
    // claude.md #176: a member value in an enum-typed position.
    if fty == 'enum' && v.fty != 'enum' {
        if EN_MEMBERS[ety] == null {
            cgUnported(`a value in a ${ety} position`)
            return v
        }
        return cgEnumCoerce(e, v, ety)
    }
    // The other direction is always a real copy, since a text is a bare
    // char* with no header in front of it to share.
    if fty == 'text' && v.fty == 'ascii' {
        text tout = cgTmp()
        cgOut(`  ${tout} = call ptr @festina_ascii_to_text(ptr ${v.v})`)
        Val asText = cgVal(tout, 'ptr', 'text')
        asText.fresh = true
        return asText
    }
    return v
}

// claude.md #256: a text literal in an ascii position, emitted
// straight into .rodata with its own INLINE {length, refcount} header
// -- the same `{i64 -1, T}`-plus-getelementptr shape every managed
// global already uses. The count is the immortal sentinel, so retain,
// release and `free` on a literal are all no-ops through the very
// checks every other immortal value goes through, and the payload
// pointer handed out is indistinguishable from a heap ascii's.
//
// That is the whole reason ascii can carry a header where text cannot:
// every ascii in existence is built by this compiler or by
// festina_ascii_alloc, so there are none of text's four provenances to
// make a header invalid for.
text func cgAsciiConst(v:text) {
    if CG_ASTR_MAP[v] != null { return CG_ASTR_MAP[v] }
    text name = `@.astr.${CG_ASTR_N}`
    CG_ASTR_N++
    int bytes = cgUtf8Bytes(v) + 1
    text ty = `{i64, i64, [${bytes} x i8]}`
    CG_EXTRA.push(`${name} = private unnamed_addr constant ${ty} {i64 ${bytes - 1}, i64 -1, [${bytes} x i8] c"${cgCEscape(v)}\\00"}`)
    text ref = `getelementptr inbounds (${ty}, ptr ${name}, i32 0, i32 2)`
    CG_ASTR_MAP[v] = ref
    return ref
}

// ---------------------------------------------------------------------
// claude.md #176: enums.
//
// An enum has TWO runtime representations, picked by what its members
// are.
//
//   - **Pure struct** (every member a struct): the value simply IS
//     whichever member struct's own pointer it currently holds,
//     SELF-TAGGED in that struct's own widened `{tag, refcount}`
//     header. No box, no allocation of its own, no unwrapping anywhere.
//     The tag word sits at payload-16 and the refcount stays at
//     payload-8, so every generic retain and release works unchanged.
//   - **Mixed** (at least one non-struct member): a small,
//     independently refcounted `{ptr tag, i64 value}` box, with the
//     value marshaled through the same i64 reinterpretation a map's
//     values already use. ONE universal shape for every mixed enum,
//     whatever its members -- the same "one fixed-size slot, type
//     agnostic" convention a map entry has.
//
// The tag is never a small integer needing a lookup table: it is a
// pointer straight to the interned type-name constant, so reading it
// back is already reading a valid `text`.

text func cgEnumTagConst(name:text) {
    return cgStringConst(name)
}

// The declaration itself: the member list, whether every member is a
// struct, and -- when it is -- which structs now need the widened
// header at every one of their construction sites.
void func cgEnumDecl(d:Node) {
    text ename = rawText(d, 'name')
    arr[Node] ms = listOf(d, 'members')
    text joined = ''
    bool pure = true
    int i = 0
    while i < ms.length {
        Ty mt = resolveTypeNode(ms[i])
        text mname = cgEnumMemberName(mt)
        if mname == '' {
            cgUnported(`an enum member this port cannot spell`)
            return
        }
        if i > 0 { joined = joined + '|' }
        joined = joined + mname
        if mt.kind != 'struct' { pure = false }
        i++
    }
    EN_MEMBERS[ename] = joined
    if pure {
        EN_PURE[ename] = 1
        arr[text] names = joined.split('|')
        int j = 0
        while j < names.length {
            CG_TAGGED[names[j]] = 1
            j++
        }
    }
}

// A member type as the TAG spells it, which is the same formatter the
// analyzer's match desugaring compares against and the same one `typeof`
// hands back at run time.
text func cgEnumMemberName(t:Ty) {
    if t == null { return '' }
    if t.kind == 'struct' { return t.name }
    if t.kind == 'prim' { return t.name }
    if t.kind == 'arr' || t.kind == 'map' {
        if t.elem == null { return '' }
        text inner = cgEnumMemberName(t.elem)
        if inner == '' { return '' }
        return `${t.kind}[${inner}]`
    }
    return ''
}

// The tag operand a struct's construction site passes, or '' for an
// ordinary struct.
text func cgStructTag(sname:text) {
    if CG_TAGGED[sname] == null { return '' }
    return cgEnumTagConst(sname)
}

// claude.md #176: `typeof x`.
//
// For a non-enum operand the runtime type IS the static type -- Festina
// has no other source of runtime polymorphism -- so this is a compile
// time constant and no runtime work at all. That is what makes
// `typeof name == 'text'` free.
//
// For an enum operand it reads the tag, which is already the answer.
// And it is always the CONCRETE member's own name: `Shape` is never a
// typeof result, `Circle` and `Square` are.
Val func cgTypeof(e:Node) {
    Val none
    Val v = cgExpr(childOf(e, 'operand'))
    if CG_STUCK { return none }
    if v.fty != 'enum' {
        text tn = v.fty
        if v.fty == 'struct' || v.fty == 'table' { tn = v.sname }
        else if v.fty == 'arr' { tn = `arr[${v.ety}]` }
        else if v.fty == 'map' { tn = `map[${v.ety}]` }
        return cgVal(cgStringConst(tn), 'ptr', 'text')
    }
    // An enum-typed value reads null until it is assigned -- there is
    // no auto-vivify -- and both representations read the tag at a
    // fixed offset from the pointer, which is exactly what is unsafe on
    // a null one. `typeof x == 'Circle'` is the documented guard to
    // write BEFORE a field access, so typeof failing loudly here is
    // what keeps that guard worth writing.
    text isNull = cgTmp()
    cgOut(`  ${isNull} = icmp eq ptr ${v.v}, null`)
    text nullL = cgLabel('typeof.null')
    text okL = cgLabel('typeof.nonnull')
    cgOut(`  br i1 ${isNull}, label %${nullL}, label %${okL}`)
    cgBlockLabel(nullL)
    text nullMsg = cgStringConst(`typeof applied to a null ${v.sname} value`)
    cgOut(`  call void @festina_fail(ptr ${nullMsg})`)
    cgOut('  unreachable')
    cgBlockLabel(okL)
    text tagP = cgTmp()
    if EN_PURE[v.sname] != null {
        cgOut(`  ${tagP} = getelementptr i8, ptr ${v.v}, i64 -16`)
    } else {
        cgOut(`  ${tagP} = getelementptr %struct._FestinaEnumBox, ptr ${v.v}, i32 0, i32 0`)
    }
    text tag = cgTmp()
    cgOut(`  ${tag} = load ptr, ptr ${tagP}`)
    return cgVal(tag, 'ptr', 'text')
}

// The member of a pure-struct enum that declares a given field. The
// analyzer has already checked exactly one does.
text func cgEnumFieldOwner(ename:text, prop:text) {
    arr[text] ms = EN_MEMBERS[ename].split('|')
    int i = 0
    while i < ms.length {
        if SF_LTY[`${ms[i]}.${prop}`] != null { return ms[i] }
        i++
    }
    return ''
}

// claude.md #176: `shape.radius`.
//
// Only ever reached for a PURE-STRUCT enum -- a mixed one's field
// access is already a compile error -- so the value IS the member
// struct's own pointer and there is nothing to unwrap. What is left is
// a runtime CHECK that it really holds the member the field was
// resolved against, which fails loudly rather than reading whatever
// bytes happen to sit at that offset inside a different member.
Val func cgEnumFieldPtr(e:Node, obj:Val) {
    Val none
    text prop = rawText(e, 'prop')
    if EN_PURE[obj.sname] == null {
        cgUnported(`field ${prop} of a mixed enum`)
        return none
    }
    text owner = cgEnumFieldOwner(obj.sname, prop)
    if owner == '' {
        cgUnported(`field ${prop} of ${obj.sname}`)
        return none
    }
    text isNull = cgTmp()
    cgOut(`  ${isNull} = icmp eq ptr ${obj.v}, null`)
    text nullL = cgLabel('enumfield.null')
    text okL = cgLabel('enumfield.nonnull')
    cgOut(`  br i1 ${isNull}, label %${nullL}, label %${okL}`)
    cgBlockLabel(nullL)
    text nullMsg = cgStringConst(`field '${prop}' accessed on a null ${obj.sname} value`)
    cgOut(`  call void @festina_fail(ptr ${nullMsg})`)
    cgOut('  unreachable')
    cgBlockLabel(okL)
    text tagP = cgTmp()
    cgOut(`  ${tagP} = getelementptr i8, ptr ${obj.v}, i64 -16`)
    text tag = cgTmp()
    cgOut(`  ${tag} = load ptr, ptr ${tagP}`)
    text matches = cgTmp()
    cgOut(`  ${matches} = icmp eq ptr ${tag}, ${cgEnumTagConst(owner)}`)
    text goodL = cgLabel('enumfield.ok')
    text badL = cgLabel('enumfield.mismatch')
    cgOut(`  br i1 ${matches}, label %${goodL}, label %${badL}`)
    cgBlockLabel(badL)
    text badMsg = cgStringConst(`field '${prop}' is only valid when this ${obj.sname} value is a ${owner}`)
    cgOut(`  call void @festina_fail(ptr ${badMsg})`)
    cgOut('  unreachable')
    cgBlockLabel(goodL)
    text key = `${owner}.${prop}`
    text fp = cgTmp()
    cgOut(`  ${fp} = getelementptr %struct.${owner}, ptr ${obj.v}, i32 0, i32 ${SF_IDX[key]}`)
    Val r = cgVal(fp, SF_LTY[key], SF_FTY[key])
    if SF_FTY[key] == 'struct' || SF_FTY[key] == 'enum' { r.sname = SF_SNAME[key] }
    if SF_ETY[key] != null { r.ety = SF_ETY[key] }
    if SF_AMOR[key] != null { r.isAmor = true }
    CG_FIELD_BASE = obj
    return r
}

// claude.md #176: a member value in an enum-typed position.
//
// A pure-struct enum needs nothing: the value already IS the pointer,
// self-tagged at construction. A mixed one builds a fresh, independently
// refcounted box, which is a genuinely NEW owner of what it holds -- so
// the inner value takes the same "retain unless already fresh, copy
// unless already owned" treatment every other fresh construction site
// performs.
Val func cgEnumCoerce(e:Node, v:Val, ename:text) {
    if EN_PURE[ename] != null {
        // Identity: the value already IS the pointer, self-tagged at
        // construction. A FRESH Val rather than the same one, because
        // the caller still holds the pre-coercion value and asks the
        // cleanup about it -- mutating this one in place would change
        // the answer under it.
        Val pv = cgVal(v.v, 'ptr', 'enum')
        pv.sname = ename
        pv.fresh = v.fresh
        return pv
    }
    text memberName = v.fty
    if v.fty == 'struct' { memberName = v.sname }
    else if v.fty == 'arr' { memberName = `arr[${v.ety}]` }
    else if v.fty == 'map' { memberName = `map[${v.ety}]` }
    text stored = v.v
    if cgIsRefcounted(v.fty) {
        bool fresh = cgIsOwningRefcountedSource(e)
        if v.fresh { fresh = true }
        if fresh == false { cgOut(`  call void @festina_retain(ptr ${stored})`) }
    } else if v.fty == 'text' {
        if cgOwnsText(e, v) == false {
            text owned = cgTmp()
            cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${stored})`)
            stored = owned
        }
    }
    text tagConst = cgEnumTagConst(memberName)
    text box = cgFreshHeaderTagged('%struct._FestinaEnumBox', '')
    text tagP = cgTmp()
    cgOut(`  ${tagP} = getelementptr %struct._FestinaEnumBox, ptr ${box}, i32 0, i32 0`)
    cgOut(`  store ptr ${tagConst}, ptr ${tagP}`)
    text valP = cgTmp()
    cgOut(`  ${valP} = getelementptr %struct._FestinaEnumBox, ptr ${box}, i32 0, i32 1`)
    text raw = cgMapToI64(stored, cgLtyOf(v.fty))
    cgOut(`  store i64 ${raw}, ptr ${valP}`)
    Val r = cgVal(box, 'ptr', 'enum')
    r.sname = ename
    r.fresh = true
    return r
}

// The per-enum release wrapper, generated once.
//
// PURE STRUCT: the value is its current member's own struct pointer,
// with no allocation of its own, so there is nothing for THIS function
// to free. It reads the tag and dispatches straight to that member's
// own release, which already does its own check, field cascade and free
// at the right offset. No duplicate check is needed or even possible:
// this function's job is "which member is this", not "should this go".
//
// MIXED: the value is its own heap allocation, so this is a real
// check-then-free. The inner value is released first, dispatched by the
// same tag match, and only then is the box freed.
text func cgReleaseEnumFn(ename:text) {
    text fn = `@__festina_release_enum_${ename}`
    if CG_ENUM_REL[ename] != null { return fn }
    CG_ENUM_REL[ename] = 1
    arr[text] ms = EN_MEMBERS[ename].split('|')
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${fn}(ptr %payload) {`)
    cgBlockLabel('entry')
    if EN_PURE[ename] != null {
        // An enum-typed value reads null until assigned, and this
        // wrapper is called unconditionally at every release site --
        // so, exactly like the generic release check itself, it has to
        // test for null BEFORE reading payload-16, not just before
        // freeing. The mixed branch needs no matching guard: its only
        // dereferences are already behind a release check, which is
        // null-safe on its own.
        text isNull = cgTmp()
        cgOut(`  ${isNull} = icmp eq ptr %payload, null`)
        text nullL = cgLabel('relenum.null')
        text okL = cgLabel('relenum.nonnull')
        cgOut(`  br i1 ${isNull}, label %${nullL}, label %${okL}`)
        cgBlockLabel(nullL)
        cgOut('  ret void')
        cgBlockLabel(okL)
        text tagP = cgTmp()
        cgOut(`  ${tagP} = getelementptr i8, ptr %payload, i64 -16`)
        text tag = cgTmp()
        cgOut(`  ${tag} = load ptr, ptr ${tagP}`)
        int i = 0
        while i < ms.length {
            text matchL = cgLabel(`relenum.match${i}`)
            text contL = cgLabel(`relenum.cont${i}`)
            text cmp = cgTmp()
            cgOut(`  ${cmp} = icmp eq ptr ${tag}, ${cgEnumTagConst(ms[i])}`)
            cgOut(`  br i1 ${cmp}, label %${matchL}, label %${contL}`)
            cgBlockLabel(matchL)
            cgOut(`  call void ${cgReleaseFnFor('struct', ms[i])}(ptr %payload)`)
            cgOut('  ret void')
            cgBlockLabel(contL)
            i++
        }
        // Unreachable in a correct program: construction always writes
        // a valid member tag, and the member list never changes after
        // the declaration is resolved.
        cgOut('  unreachable')
    } else {
        text chk = cgTmp()
        cgOut(`  ${chk} = call i8 @festina_release_check(ptr %payload)`)
        text cond = cgTmp()
        cgOut(`  ${cond} = icmp ne i8 ${chk}, 0`)
        text freeL = cgLabel('relenum.free')
        text doneL = cgLabel('relenum.done')
        cgOut(`  br i1 ${cond}, label %${freeL}, label %${doneL}`)
        cgBlockLabel(freeL)
        text tagP = cgTmp()
        cgOut(`  ${tagP} = getelementptr %struct._FestinaEnumBox, ptr %payload, i32 0, i32 0`)
        text tag = cgTmp()
        cgOut(`  ${tag} = load ptr, ptr ${tagP}`)
        text valP = cgTmp()
        cgOut(`  ${valP} = getelementptr %struct._FestinaEnumBox, ptr %payload, i32 0, i32 1`)
        text raw = cgTmp()
        cgOut(`  ${raw} = load i64, ptr ${valP}`)
        int j = 0
        while j < ms.length {
            text mfty = cgEnumMemberFty(ms[j])
            if mfty == 'text' || cgIsRefcounted(mfty) {
                text matchL = cgLabel(`relenum.vmatch${j}`)
                text contL = cgLabel(`relenum.vcont${j}`)
                text cmp = cgTmp()
                cgOut(`  ${cmp} = icmp eq ptr ${tag}, ${cgEnumTagConst(ms[j])}`)
                cgOut(`  br i1 ${cmp}, label %${matchL}, label %${contL}`)
                cgBlockLabel(matchL)
                text inner = cgMapFromI64(raw, cgLtyOf(mfty))
                if mfty == 'text' {
                    cgOut(`  call void @free(ptr ${inner})`)
                } else {
                    cgOut(`  call void ${cgReleaseFnFor(mfty, cgEnumMemberKey(ms[j]))}(ptr ${inner})`)
                }
                cgOut(`  br label %${contL}`)
                cgBlockLabel(contL)
            }
            j++
        }
        text header = cgTmp()
        cgOut(`  ${header} = getelementptr i8, ptr %payload, i64 -8`)
        cgOut(`  call void @festina_free_z(ptr ${header})`)
        cgOut(`  br label %${doneL}`)
        cgBlockLabel(doneL)
        cgOut('  ret void')
    }
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return fn
}

// A member's own fty, from the name the declaration recorded. A struct
// member is spelled by its NAME, which is what distinguishes it from a
// primitive.
text func cgEnumMemberFty(m:text) {
    if SF_NAMES[m] != null { return 'struct' }
    if m.startsWith('arr[') { return 'arr' }
    if m.startsWith('map[') { return 'map' }
    return m
}

// And the second half of its release key -- a struct's own name, or a
// container's element type.
text func cgEnumMemberKey(m:text) {
    if SF_NAMES[m] != null { return m }
    if m.startsWith('arr[') { return m.slice(4, m.length - 1) }
    if m.startsWith('map[') { return m.slice(4, m.length - 1) }
    return ''
}

// ---------------------------------------------------------------------
// Maps.
//
// Every map runtime function deals in a raw i64 payload whatever T is
// -- `festina_map_get` has no idea what a given map's values are -- so
// the compiler reinterprets in both directions at every boundary, and
// picks the "key not present" answer itself at compile time.

text func cgMapToI64(v:text, vlty:text) {
    if vlty == 'i64' { return v }
    text out = cgTmp()
    if vlty == 'double' { cgOut(`  ${out} = bitcast double ${v} to i64`) }
    else if vlty == 'i8' { cgOut(`  ${out} = zext i8 ${v} to i64`) }
    else { cgOut(`  ${out} = ptrtoint ptr ${v} to i64`) }
    return out
}

text func cgMapFromI64(raw:text, vlty:text) {
    if vlty == 'i64' { return raw }
    text out = cgTmp()
    if vlty == 'double' { cgOut(`  ${out} = bitcast i64 ${raw} to double`) }
    else if vlty == 'i8' { cgOut(`  ${out} = trunc i64 ${raw} to i8`) }
    else { cgOut(`  ${out} = inttoptr i64 ${raw} to ptr`) }
    return out
}

// claude.md #72: "if the key is not present, the result is null" --
// and which bit pattern that is depends on T, which only the compiler
// knows. The float one is a NaN; the bool one is 2, a value no real
// `bool` can hold.
// The null of a Festina type, as a constant in its own LLVM type --
// distinct from cgMapMissing, which answers the same question in the
// raw i64 every map call deals in.
text func cgNullValue(fty:text) {
    // claude.md #91: an unset colour is 'none', not 0 -- 0 is a real
    // colour (opaque black), so a zero default would silently paint.
    if fty == 'color' { return '-1' }
    if fty == 'float' { return '0x7FF8000000000000' }
    if fty == 'bool' { return '2' }
    if fty == 'int' { return '-9223372036854775808' }
    return 'null'
}

text func cgMapMissing(vlty:text) {
    if vlty == 'double' { return '9221120237041090560' }
    if vlty == 'i8' { return '2' }
    if vlty == 'ptr' { return '0' }
    return '-9223372036854775808'
}

// A key expression and whether the buffer it produced has an owner.
// The two cannot be recovered from each other: claude.md #302 renders
// a non-text key, which makes a fresh buffer out of an expression that
// looks borrowed.
struct MapKey {
    v:text
    owned:bool
}

// claude.md #302: a key may be any type with a text form, rendered
// exactly as `log()` and `${...}` render it. A `text` key is used as
// it stands and is owned only if its own expression owns it.
MapKey func cgMapKey(e:Node) {
    MapKey k
    Val v = cgExpr(e)
    if CG_STUCK { return k }
    if v.fty == 'text' {
        k.v = v.v
        k.owned = cgOwnsText(e, v)
        return k
    }
    Val r = cgToText(v)
    if CG_STUCK { return k }
    k.v = r.v
    k.owned = true
    return k
}

// `m[k]` -- entries and capacity read straight out of the map's own
// storage. No `count`: festina_map_get scans buckets by capacity, not
// a dense range, so a read never needed it.
Val func cgMapGet(objV:text, vty:text, keyV:text) {
    text vlty = cgElemLty(vty)
    text entP = cgTmp()
    cgOut(`  ${entP} = getelementptr %struct._FestinaMap, ptr ${objV}, i32 0, i32 1`)
    text ent = cgTmp()
    cgOut(`  ${ent} = load ptr, ptr ${entP}`)
    text capP = cgTmp()
    cgOut(`  ${capP} = getelementptr %struct._FestinaMap, ptr ${objV}, i32 0, i32 2`)
    text cap = cgTmp()
    cgOut(`  ${cap} = load i64, ptr ${capP}`)
    text raw = cgTmp()
    cgOut(`  ${raw} = call i64 @festina_map_get(ptr ${ent}, i64 ${cap}, ptr ${keyV}, i64 ${cgMapMissing(vlty)})`)
    text out = cgMapFromI64(raw, vlty)
    if SF_NAMES[vty] != null { return cgStructVal(out, vty) }
    // A row read out of a map, on exactly a struct's terms: the value
    // type here is the TABLE name, so a plain cgVal would hand back a
    // value whose fty was 'People' -- a type nothing downstream knows
    // -- instead of a row that remembers which table it came from.
    if TBL_COLS[vty] != null { return cgTableVal(out, vty) }
    // claude.md #141: a function value out of a map, on the same terms
    // -- its SIGNATURE has to survive the read, or a call through the
    // entry has nothing to spell its types with.
    if cgIsFuncElem(vty) { return cgFuncVal(out, cgFuncElemSig(vty)) }
    // And a nested container, whose own element type is the second
    // half of the key rather than the whole of it.
    if cgIsNestedElem(vty) { return cgElemVal(out, vty) }
    return cgVal(out, vlty, vty)
}

// `m[k] = v`, and every entry of a map literal, which is the same
// call. Unlike a read this needs the map's own header ADDRESS: a set
// can rehash the whole table and has to write the new
// count/entries/capacity/tombstones back for the change to stick,
// which is why all four fields are passed as pointers.
//
// Scalar value types only. A refcounted or `text` value has to find
// and release whatever the key mapped to before -- there is no fixed
// address to load an old value from, so it takes a festina_map_get of
// its own first -- and that is its own piece of work.
void func cgMapSet(mapPtr:text, vty:text, keyV:text, valV:text, keyOwned:bool, valOwning:bool) {
    text vlty = cgElemLty(vty)
    text countP = cgTmp()
    cgOut(`  ${countP} = getelementptr %struct._FestinaMap, ptr ${mapPtr}, i32 0, i32 0`)
    text entP = cgTmp()
    cgOut(`  ${entP} = getelementptr %struct._FestinaMap, ptr ${mapPtr}, i32 0, i32 1`)
    text capP = cgTmp()
    cgOut(`  ${capP} = getelementptr %struct._FestinaMap, ptr ${mapPtr}, i32 0, i32 2`)
    text tombP = cgTmp()
    cgOut(`  ${tombP} = getelementptr %struct._FestinaMap, ptr ${mapPtr}, i32 0, i32 3`)
    // claude.md #80: a refcounted value has to give back whatever the
    // key mapped to before. There is no fixed address to load an old
    // value from -- a key may or may not be present and
    // festina_map_set does not say which -- so festina_map_get with a
    // null default finds it, which is safe unconditionally: 0 can
    // never be a real heap pointer, so it only ever means "nothing to
    // release".
    text oldPtr = ''
    text oldFn = ''
    text stored = valV
    if cgElemOwnsSomething(vty) {
        text ent = cgTmp()
        cgOut(`  ${ent} = load ptr, ptr ${entP}`)
        text cap = cgTmp()
        cgOut(`  ${cap} = load i64, ptr ${capP}`)
        text oldRaw = cgTmp()
        cgOut(`  ${oldRaw} = call i64 @festina_map_get(ptr ${ent}, i64 ${cap}, ptr ${keyV}, i64 0)`)
        text old = cgTmp()
        cgOut(`  ${old} = inttoptr i64 ${oldRaw} to ptr`)
        if vty == 'text' {
            // claude.md #83: text is copied rather than retained, and
            // the old buffer is freed BEFORE the set rather than after
            // -- there is no cycle trial behind a free, so nothing
            // needs the entry to be updated first.
            if valOwning == false {
                text o = cgTmp()
                cgOut(`  ${o} = call ptr @festina_text_own(ptr ${stored})`)
                stored = o
            }
            cgOut(`  call void @free(ptr ${old})`)
        } else {
            if valOwning == false {
                cgOut(`  call void @festina_retain(ptr ${stored})`)
            }
            // Resolved HERE, before the value's own reinterpretation
            // takes a temp -- generating the value type's cascade is
            // what this call may do, and those temps come first.
            oldPtr = old
            // Through the ELEMENT dispatch, not a hardcoded 'struct'.
            // The two agree for a struct value type, which is why the
            // narrower spelling survived this long -- but a map of
            // rows, of handles, or of containers all need their own
            // release here, and the generic one would drop a row's
            // columns, a blob's buffer or an inner array's elements on
            // the floor.
            oldFn = cgElemReleaseFn(vty)
        }
    }
    text raw = cgMapToI64(stored, vlty)
    cgOut(`  call void @festina_map_set(ptr ${countP}, ptr ${entP}, ptr ${capP}, ptr ${tombP}, ptr ${keyV}, i64 ${raw})`)
    // claude.md #120: DEFERRED until after the set. A cycle trial run
    // by that release must never find the entry still pointing at the
    // value whose count it has just dropped.
    if oldPtr != '' {
        cgOut(`  call void ${oldFn}(ptr ${oldPtr})`)
    }
    // claude.md #97: festina_map_set strdups the key, so a key the
    // caller allocated has no owner left once this returns. Freed here
    // rather than at each call site so the literal path and the
    // assignment path get it from one place.
    if keyOwned { cgOut(`  call void @free(ptr ${keyV})`) }
}

// `{ 'a': 1, 'b': 2 }`. Unlike an array literal the header comes
// FIRST: festina_map_set mutates it in place once per entry, in source
// order, so a repeated key ends up last-one-wins with no dedup pass.
Val func cgMapLit(e:Node, vty:text, header:text) {
    Val none
    if vty == '' || cgElemLty(vty) == '' {
        cgUnported('map literal of a non-scalar type')
        return none
    }
    text into = header
    if into == '' { into = cgFreshHeader('%struct._FestinaMap') }
    // Each entry is a `#pair` node -- festina/parser.py stores them as
    // tuples, which the canonical dump renders exactly like a list, so
    // the port models them as a node with an `a` and a `b`.
    arr[Node] entries = listOf(e, 'entries')
    int i = 0
    while i < entries.length {
        MapKey k = cgMapKey(childOf(entries[i], 'a'))
        if CG_STUCK { return none }
        Val v = cgExprExpecting(childOf(entries[i], 'b'), vty, '')
        if CG_STUCK { return none }
        if cgValIsElem(v, vty) == false {
            cgUnported(`map literal value of type ${v.fty} in a map of ${vty}`)
            return none
        }
        cgMapSet(into, vty, k.v, v.v, k.owned, cgMapValOwns(vty, childOf(entries[i], 'b'), v))
        i++
    }
    return cgMapVal(into, vty)
}

// claude.md #111: `delete m[k]`, JS-shaped -- the entry stops existing,
// the count drops and forEach skips it.
//
// count and tombstones are out-params (a delete either removes a live
// entry or converts it into a tombstone); capacity is read by VALUE,
// because a delete never grows the table. That asymmetry is the whole
// difference between this call and a set's.
//
// The last argument is a per-value-type release trampoline, needed only
// when the values themselves own something. A scalar map passes null.
// claude.md #111: `free name` releases whatever the binding holds and
// then NULLS the binding. The null store is half the design rather
// than tidying: every release in this runtime is null-safe, so the
// automatic scope-exit release that may later visit this same binding
// finds null and does nothing. Manual and automatic reclamation
// coexist with no bookkeeping between them, `free x` twice is a no-op
// rather than a double free, and use-after-free THROUGH THIS BINDING
// is impossible -- reading x afterwards reads null, the ordinary
// absent value.
//
// A refcounted binding is DECREMENTED, not forcibly freed: an aliased
// value survives until its other references drop. A text buffer is
// exclusively owned (claude.md #83) and so is freed outright. A scalar
// has nothing to release and `free` degenerates to `x = null` -- which
// is why the null store is emitted for every type and the release for
// only some.
//
// decisions.md #283/#284: `clear` is the same statement with
// `zeroing`, and the intent cannot ride on this call site, because a
// release runs a cascade this site does not walk. It travels as
// runtime state set around the whole cascade instead, and every free
// inside consults it -- so a value still referenced elsewhere is
// neither freed nor zeroed, the flag being read only at a free that
// actually happens.
void func cgFree(s:Node) {
    text name = rawText(s, 'name')
    text slot = cgSlotOf(name)
    if slot == '' {
        cgUnported(`free of ${name}`)
        return
    }
    text fty = cgFtyOf(name)
    text lty = cgLtyOf(fty)
    if lty == '' {
        cgUnported(`free of a ${fty}`)
        return
    }
    bool zeroing = fieldOf(s, 'zeroing').raw == 'true'
    if lty == 'ptr' {
        text old = cgTmp()
        cgOut(`  ${old} = load ptr, ptr ${slot}`)
        if cgIsRefcounted(fty) {
            // Resolved before the calls are emitted, because resolving
            // may GENERATE the cascade and its temps come first.
            text relFn = cgReleaseFnFor(fty, cgRelKeyOf(name))
            if zeroing { cgOut('  call void @festina_begin_clearing()') }
            cgOut(`  call void ${relFn}(ptr ${old})`)
            if zeroing { cgOut('  call void @festina_end_clearing()') }
        } else if fty == 'text' {
            if zeroing {
                cgOut(`  call void @festina_clear_text(ptr ${old})`)
            } else {
                cgOut(`  call void @free(ptr ${old})`)
            }
        }
        cgOut(`  store ptr null, ptr ${slot}`)
        return
    }
    cgOut(`  store ${lty} ${cgNullValue(fty)}, ptr ${slot}`)
}

// claude.md #157/#235: `try { A } catch (name:text) { B }`.
//
// The setjmp call is emitted RIGHT HERE, into the enclosing function's
// own IR, rather than behind a runtime helper -- setjmp only captures
// a valid jump target while its OWN calling frame is still live, and a
// helper that calls it and returns has already invalidated that frame
// by the time a later throw tries to jump back into it. Emitting it
// here makes the "calling function" the one containing the try, which
// by construction cannot have returned yet.
//
// libc's setjmp rather than the llvm.eh.sjlj intrinsics: those have no
// lowering at all on wasm32 or AArch64 and a broken one on x86_64
// Windows. Structurally this is a plain two-way branch, exactly like an
// `if` -- 0 is the first, normal arrival and runs A; nonzero means a
// throw's longjmp landed straight back here and runs B.
//
// A's frame gets one extra entry, a try-frame MARKER, in a wrapper
// frame of its own, so that any exit from A -- fallthrough, return,
// break, continue, however deeply nested -- pops the runtime's catch
// frame through the same walk that frees every other local.
void func cgTry(s:Node) {
    text bufp = cgTmp()
    cgOut(`  ${bufp} = alloca [1024 x i8], align 16`)
    text rc = cgTmp()
    cgOut(`  ${rc} = call i32 @_setjmp(ptr ${bufp}, ptr null)`)
    text isCatch = cgTmp()
    cgOut(`  ${isCatch} = icmp ne i32 ${rc}, 0`)
    text tryL = cgLabel('try.body')
    text catchL = cgLabel('try.catch')
    text endL = cgLabel('try.end')
    cgOut(`  br i1 ${isCatch}, label %${catchL}, label %${tryL}`)

    cgBlockLabel(tryL)
    CG_TERM = false
    cgOut(`  call void @festina_try_push(ptr ${bufp})`)
    cgPushFrame()
    cgTrackTryFrame()
    cgBlockInto(childOf(s, 'try_body'))
    cgPopFrame()
    bool tryTerm = CG_TERM
    if tryTerm == false { cgOut(`  br label %${endL}`) }

    cgBlockLabel(catchL)
    CG_TERM = false
    // festina_try_error hands over an OWNED text value -- the runtime's
    // own copy, made when the throw happened -- bound as an ordinary
    // local, so its scope-exit cleanup is the same generic text-local
    // handling every other text local gets rather than anything
    // special-cased for this one.
    text errVal = cgTmp()
    cgOut(`  ${errVal} = call ptr @festina_try_error()`)
    text errSlot = cgTmp()
    cgOut(`  ${errSlot} = alloca ptr`)
    cgOut(`  store ptr ${errVal}, ptr ${errSlot}`)
    text cvar = rawText(s, 'catch_var')
    text savedSlot = ''
    text savedFty = ''
    if L_SLOT[cvar] != null { savedSlot = L_SLOT[cvar] }
    if L_FTY[cvar] != null { savedFty = L_FTY[cvar] }
    L_SLOT[cvar] = errSlot
    L_FTY[cvar] = 'text'
    cgPushFrame()
    cgTrackLive('text', errSlot, '')
    cgBlockInto(childOf(s, 'catch_body'))
    cgPopFrame()
    if savedSlot != '' { L_SLOT[cvar] = savedSlot } else { L_SLOT[cvar] = null }
    if savedFty != '' { L_FTY[cvar] = savedFty } else { L_FTY[cvar] = null }
    bool catchTerm = CG_TERM
    if catchTerm == false { cgOut(`  br label %${endL}`) }

    if tryTerm && catchTerm {
        CG_TERM = true
        return
    }
    cgBlockLabel(endL)
    CG_TERM = false
}

// claude.md #157/#236: `throw expr`. The message is coerced to text
// exactly as `fail()` coerces its own, and -- unlike fail -- an
// ALIASED text needs an owning copy first, because festina_throw is
// handed a pointer the unwinding is about to release.
//
// With a `try` anywhere in the program, no scope walk is emitted here
// at all: every tracked binding is already on the runtime's cleanup
// stack, and festina_throw releases exactly the entries above the
// catching frame -- this function's locals since the try, and every
// intermediate frame's, which no generated code here could reach. The
// two designs must not be combined; freeing here as well would be a
// double free.
void func cgThrow(s:Node) {
    Node ex = childOf(s, 'expr')
    Val v = cgExpr(ex)
    if CG_STUCK { return }
    Val t = cgToText(v)
    if CG_STUCK { return }
    text val = t.v
    if v.fty == 'text' {
        if cgOwnsText(ex, v) == false {
            text owned = cgTmp()
            cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${val})`)
            val = owned
        }
    }
    if CG_HAS_TRY == false {
        // A throw with nothing to unwind to is fail(), and the old
        // walk stays purely so the IR is unchanged there.
        CG_SKIP_TRY_POP = true
        cgFreeFrom(0)
        CG_SKIP_TRY_POP = false
    }
    cgOut(`  call void @festina_throw(ptr ${val})`)
}

// `delete s.field` / `delete row.column`. The field pointer is
// resolved through the shared path, so the object is emitted exactly
// once -- by the caller, which already did.
//
// claude.md #120: the NULL is stored BEFORE the old value is released.
// A cycle trial run by that release must never find the field still
// pointing at the value whose count it has just dropped, which is the
// same ordering a field reassignment already uses.
void func cgDeleteField(s:Node, target:Node, obj:Val) {
    if fieldOf(target, 'computed').raw == 'true' {
        cgUnported(`delete of a computed member on a ${obj.fty}`)
        return
    }
    text prop = rawText(target, 'prop')
    text fty = ''
    text fkey = ''
    text fp = ''
    if obj.fty == 'struct' {
        text key = `${obj.sname}.${prop}`
        if SF_LTY[key] == null {
            cgUnported(`field ${prop} of ${obj.sname}`)
            return
        }
        fty = SF_FTY[key]
        if fty == 'struct' { fkey = SF_SNAME[key] }
        else if SF_ETY[key] != null { fkey = SF_ETY[key] }
        fp = cgTmp()
        cgOut(`  ${fp} = getelementptr %struct.${obj.sname}, ptr ${obj.v}, i32 0, i32 ${SF_IDX[key]}`)
    } else {
        text ckey = `${obj.sname}.${prop}`
        if TB_FTY[ckey] == null {
            cgUnported(`column ${prop} of ${obj.sname}`)
            return
        }
        fty = TB_FTY[ckey]
        fp = cgTmp()
        cgOut(`  ${fp} = getelementptr i8, ptr ${obj.v}, i64 ${TB_IDX[ckey] * 8}`)
    }
    text lty = cgLtyOf(fty)
    if lty == '' {
        cgUnported(`delete of a ${fty} field`)
        return
    }
    text old = ''
    if lty == 'ptr' {
        old = cgTmp()
        cgOut(`  ${old} = load ptr, ptr ${fp}`)
    }
    cgOut(`  store ${lty} ${cgNullValue(fty)}, ptr ${fp}`)
    if cgIsRefcounted(fty) {
        cgOut(`  call void ${cgReleaseFnFor(fty, fkey)}(ptr ${old})`)
    } else if fty == 'text' {
        cgOut(`  call void @free(ptr ${old})`)
    }
    if obj.fty == 'table' {
        // claude.md #111: the presence bit, one slot past the columns.
        // A table past its sixty-fourth column has no bit to clear.
        int idx = TB_IDX[`${obj.sname}.${prop}`]
        if idx < 64 {
            text maskP = cgTmp()
            cgOut(`  ${maskP} = getelementptr i8, ptr ${obj.v}, i64 ${TBL_NCOLS[obj.sname] * 8}`)
            text mask = cgTmp()
            cgOut(`  ${mask} = load i64, ptr ${maskP}`)
            text cleared = cgTmp()
            // Signed decimal, which is what LLVM's own i64 literal
            // grammar takes: the complement of a set bit is negative.
            cgOut(`  ${cleared} = and i64 ${mask}, ${~(1 << idx)}`)
            cgOut(`  store i64 ${cleared}, ptr ${maskP}`)
        }
    }
}

void func cgDelete(s:Node) {
    Node target = childOf(s, 'target')
    if target == null || target.kind != 'Member' {
        cgUnported('delete of a non-member target')
        return
    }
    Val obj = cgExpr(childOf(target, 'obj'))
    if CG_STUCK { return }
    // claude.md #111: `delete s.field` on a STRUCT or a table ROW --
    // the field is released and reads null afterwards, which is a
    // reassignment to null with one extra effect on a row (its presence
    // bit clears, so undefined() reports it exactly like a column the
    // query never selected).
    if obj.fty == 'struct' || obj.fty == 'table' {
        cgDeleteField(s, target, obj)
        return
    }
    if obj.fty != 'map' {
        cgUnported(`delete through a ${obj.fty}`)
        return
    }
    if obj.ety == '' {
        cgUnported('delete from a map of a non-scalar type')
        return
    }
    MapKey k
    if fieldOf(target, 'computed').raw == 'true' {
        k = cgMapKey(childOf(target, 'prop'))
        if CG_STUCK { return }
    } else {
        // `delete m.name` -- the property is a bare name, so the key is
        // a string constant rather than an expression, and nothing owns
        // it.
        k.v = cgStringConst(rawText(target, 'prop'))
        k.owned = false
    }
    text countP = cgTmp()
    cgOut(`  ${countP} = getelementptr %struct._FestinaMap, ptr ${obj.v}, i32 0, i32 0`)
    text entP = cgTmp()
    cgOut(`  ${entP} = getelementptr %struct._FestinaMap, ptr ${obj.v}, i32 0, i32 1`)
    text capP = cgTmp()
    cgOut(`  ${capP} = getelementptr %struct._FestinaMap, ptr ${obj.v}, i32 0, i32 2`)
    text cap = cgTmp()
    cgOut(`  ${cap} = load i64, ptr ${capP}`)
    text tombP = cgTmp()
    cgOut(`  ${tombP} = getelementptr %struct._FestinaMap, ptr ${obj.v}, i32 0, i32 3`)
    // A deleted entry's VALUE has to be given back, and the runtime
    // cannot do it: a map's buckets are opaque to codegen's element
    // walk and codegen's types are opaque to the runtime, so the two
    // meet at a generated trampoline, exactly as the release cascade
    // does. A scalar value owns nothing and passes null.
    text delFn = 'null'
    if cgElemOwnsSomething(obj.ety) { delFn = cgMapReleaseTrampoline(obj.ety) }
    cgOut(`  call i8 @festina_map_delete(ptr ${countP}, ptr ${entP}, i64 ${cap}, ptr ${tombP}, ptr ${k.v}, ptr ${delFn})`)
    if k.owned { cgOut(`  call void @free(ptr ${k.v})`) }
}

Val func cgMemberRead(e:Node) {
    Val none
    // --- the chain frame opens. See CG_CHAIN_RECV's own note above.
    Node recvNode = childOf(e, 'obj')
    bool nested = false
    if CG_CHAIN_RECV.length > 0 { nested = CG_CHAIN_RECV[0] == e }
    arr[Node] savedRecv = CG_CHAIN_RECV
    arr[Node] savedPendE = CG_PEND_E
    arr[Val] savedPendV = CG_PEND_V
    if nested == false {
        CG_PEND_E = []
        CG_PEND_V = []
    }
    arr[Node] hold = []
    hold.push(recvNode)
    CG_CHAIN_RECV = hold

    Val fp = cgFieldPtr(e)
    Val base = CG_FIELD_BASE
    bool direct = CG_FIELD_DIRECT
    Val out
    bool ok = CG_STUCK == false
    if ok && direct == false {
        if cgLtyOf(fp.fty) == '' {
            cgUnported(`read of a ${fp.fty} field`)
            ok = false
        } else {
            out = cgLoadFieldValue(fp)
            if CG_STUCK { ok = false }
        }
    }

    // --- and closes, whatever happened inside it.
    CG_CHAIN_RECV = savedRecv
    arr[Node] pendE = []
    arr[Val] pendV = []
    if nested == false {
        pendE = CG_PEND_E
        pendV = CG_PEND_V
    }
    CG_PEND_E = savedPendE
    CG_PEND_V = savedPendV

    if ok == false { return none }
    // Already a value, with its receiver already released -- there is
    // nothing left for this function to load or to own, and nothing
    // for the chain to decide either.
    if direct {
        CG_FIELD_DIRECT = false
        return fp
    }
    // An INNER link: park the receiver and hand the field value back
    // untouched. Whether that receiver is releasable depends on a type
    // this frame cannot see yet -- the one the whole chain ends in.
    if nested {
        CG_PEND_E.push(recvNode)
        CG_PEND_V.push(base)
        return out
    }
    // claude.md #117: the field's value points INTO a base this
    // expression owns and is about to release, so its own ownership is
    // minted first -- a refcounted field retains, a text one copies --
    // and only then is the base released. Its cascade then decrements
    // the just-retained value back to exactly the one reference this
    // expression holds. A scalar needs no minting: its loaded value
    // survives the base by copy.
    return cgReleaseMemberChain(pendE, pendV, recvNode, base, out)
}

// `.length` on a `text` or an `arr[T]`. Two different mechanisms behind
// one spelling: a text length is a runtime call (a UTF-8 code-point
// walk -- claude.md #253's own reason for `ascii` existing), while an
// array's is a field of the header it already has.
// claude.md #262: all four branches end the same way. `pendE`/`pendV`
// are the chain's parked owning bases, and DROPPING them (which all
// four used to do) is a leak of the whole object the field came from.
// When the park is non-empty the direct receiver is necessarily a
// member load, an alias into a parked base's graph -- so only the base
// may be released, and releasing the alias as well is a double free.
Val func cgLengthOf(e:Node, obj:Val, pendE:arr[Node], pendV:arr[Val],
                    havePend:bool) {
    Val none
    if obj.fty == 'text' {
        text out = cgTmp()
        cgOut(`  ${out} = call i64 @festina_text_length(ptr ${obj.v})`)
        // A receiver this expression allocated -- `f().length` -- has
        // no owner left once the length is taken. text is not in the
        // refcounted family (claude.md #83), so this is a direct free
        // rather than the chain's own release.
        if pendE.length > 0 { cgReleaseChainBases(pendE, pendV) }
        else { cgFreeTextTemp(childOf(e, 'obj'), obj) }
        return cgVal(out, 'i64', 'int')
    }
    // claude.md #256: an ascii's length is already sitting in its own
    // header at payload-16 -- a LOAD, not a call, and certainly not
    // text's code-point walk. This is the entire reason the type
    // exists.
    if obj.fty == 'ascii' {
        text lenP = cgTmp()
        cgOut(`  ${lenP} = getelementptr i8, ptr ${obj.v}, i64 -16`)
        text out = cgTmp()
        cgOut(`  ${out} = load i64, ptr ${lenP}`)
        if pendE.length > 0 { cgReleaseChainBases(pendE, pendV) }
        else { cgReleaseOwnedReceiver(childOf(e, 'obj'), obj) }
        return cgVal(out, 'i64', 'int')
    }
    // A blob's length is a runtime call, not a header field: unlike an
    // array, a blob handle does not carry one.
    if obj.fty == 'blob' {
        text out = cgTmp()
        cgOut(`  ${out} = call i64 @festina_blob_length(ptr ${obj.v})`)
        if pendE.length > 0 { cgReleaseChainBases(pendE, pendV) }
        else { cgReleaseOwnedReceiver(childOf(e, 'obj'), obj) }
        return cgVal(out, 'i64', 'int')
    }
    if obj.fty == 'arr' {
        text lenP = cgTmp()
        cgOut(`  ${lenP} = getelementptr %struct._FestinaArray, ptr ${obj.v}, i32 0, i32 0`)
        text out = cgTmp()
        cgOut(`  ${out} = load i64, ptr ${lenP}`)
        // An array's length is an i64 copy that owes the array nothing,
        // so the direct receiver is releasable here alongside the park
        // -- the one branch of the four that drains both. `noOut` has
        // no type, which is how the drain is told there is no escaping
        // value to mint for.
        if havePend {
            Val noOut
            cgReleaseMemberChain(pendE, pendV, childOf(e, 'obj'), obj, noOut)
        }
        return cgVal(out, 'i64', 'int')
    }
    cgUnported(`.length on ${obj.fty}`)
    return none
}

// claude.md #119: the COMPUTED half of #117's chain ownership.
// `getRows()[0]`, `line.split(' ')[0]` -- a computed member whose
// receiver this expression owns has the same dilemma a field read
// does: releasing the container before the element escapes would free
// the element too, and not releasing it at all leaks the whole
// container, because nothing else will ever own it. The answer is the
// same one instruction: mint the element's own ownership FIRST --
// retain a refcounted one, copy a text one -- and only then release
// the container, whose element cascade decrements the just-retained
// value back to exactly the one reference this expression holds.
//
// A scalar element needs no minting: its loaded value survives the
// container by copy, so the container is simply released.
Val func cgMintAndReleaseComputed(e:Node, out:Val, obj:Val) {
    if cgIsRefcounted(obj.fty) == false { return out }
    if cgIsOwningRefcountedSource(childOf(e, 'obj')) == false { return out }
    if cgIsRefcounted(out.fty) {
        cgOut(`  call void @festina_retain(ptr ${out.v})`)
        out.fresh = true
    } else if out.fty == 'text' {
        text owned = cgTmp()
        cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${out.v})`)
        out.v = owned
        out.fresh = true
    }
    cgOut(`  call void ${cgReleaseFnFor(obj.fty, cgRelKeyVal(obj))}(ptr ${obj.v})`)
    return out
}

// `xs[i]` on an array: the object, then the INDEX, then the data
// pointer. That order is the original's and it is observable -- an
// index expression with side effects of its own runs before the data
// pointer is loaded, not after.
Val func cgIndexRead(e:Node, obj:Val) {
    Val none
    if obj.fty == 'map' {
        if obj.ety == '' {
            cgUnported('indexing a map of a non-scalar type')
            return none
        }
        MapKey k = cgMapKey(childOf(e, 'prop'))
        if CG_STUCK { return none }
        Val r = cgMapGet(obj.v, obj.ety, k.v)
        // A key this expression rendered or allocated has no owner once
        // the lookup is done -- festina_map_get only reads it.
        if k.owned { cgOut(`  call void @free(ptr ${k.v})`) }
        return cgMintAndReleaseComputed(e, r, obj)
    }
    // claude.md #256: one of the 128 immortal single-character
    // singletons -- O(1) and no allocation, where text[i] both walks
    // and mallocs. Deliberately NOT treated as an owning temporary:
    // the result is immortal, so a release for it would be a no-op at
    // best and misleading at worst.
    if obj.fty == 'ascii' {
        Val aidx2 = cgExpr(childOf(e, 'prop'))
        if CG_STUCK { return none }
        text aout2 = cgTmp()
        cgOut(`  ${aout2} = call ptr @festina_ascii_char_at(ptr ${obj.v}, i64 ${aidx2.v})`)
        cgReleaseOwnedReceiver(childOf(e, 'obj'), obj)
        return cgVal(aout2, 'ptr', 'ascii')
    }
    if obj.fty != 'arr' {
        cgUnported(`indexing a ${obj.fty}`)
        return none
    }
    if obj.ety == '' {
        cgUnported('indexing an array of a non-scalar type')
        return none
    }
    Val idx = cgExpr(childOf(e, 'prop'))
    if CG_STUCK { return none }
    if idx.fty != 'int' {
        cgUnported(`array index of type ${idx.fty}`)
        return none
    }
    text elemLty = cgElemLty(obj.ety)
    text dataP = cgTmp()
    cgOut(`  ${dataP} = getelementptr %struct._FestinaArray, ptr ${obj.v}, i32 0, i32 1`)
    text dataV = cgTmp()
    cgOut(`  ${dataV} = load ptr, ptr ${dataP}`)
    text slot = cgTmp()
    cgOut(`  ${slot} = getelementptr ${elemLty}, ptr ${dataV}, i64 ${idx.v}`)
    text out = cgTmp()
    cgOut(`  ${out} = load ${elemLty}, ptr ${slot}`)
    return cgMintAndReleaseComputed(e, cgElemVal(out, obj.ety), obj)
}

// Every member access, computed or not, dispatched on the receiver's
// own type once it has been emitted exactly once.
Val func cgMemberAccess(e:Node) {
    Val none
    bool computed = fieldOf(e, 'computed').raw == 'true'
    // claude.md #71: `environment.NAME` and `environment[keyExpr]`.
    // Intercepted before the object is emitted at all, because
    // `environment` is not a value -- there is nothing to load, and
    // evaluating it would report an unknown name. The dot form's key
    // is a compile-time constant; the bracket form's is an ordinary
    // text expression, and both end at the same call.
    Node envObj = childOf(e, 'obj')
    if envObj != null {
        if envObj.kind == 'Identifier' {
            if rawText(envObj, 'name') == 'environment' {
                if cgSlotOf('environment') == '' {
                    return cgEnvironmentGet(e, computed)
                }
            }
        }
    }
    if computed == false {
        // A struct field still goes the long way round, because
        // cgFieldPtr is shared with the assignment path and emits the
        // object itself.
        if rawText(e, 'prop') != 'length' { return cgMemberRead(e) }
        // claude.md #108/#262: `.length` takes part in the member chain
        // like any other member load -- `mkOuter().inner.b.length` owes
        // exactly one release, for the call at the bottom. The frame
        // opens here, around the receiver's own emission, and cgLengthOf
        // drains it.
        Node lenRecv = childOf(e, 'obj')
        bool lnested = false
        if CG_CHAIN_RECV.length > 0 { lnested = CG_CHAIN_RECV[0] == e }
        arr[Node] lsavedRecv = CG_CHAIN_RECV
        arr[Node] lsavedE = CG_PEND_E
        arr[Val] lsavedV = CG_PEND_V
        if lnested == false {
            CG_PEND_E = []
            CG_PEND_V = []
        }
        arr[Node] lhold = []
        lhold.push(lenRecv)
        CG_CHAIN_RECV = lhold

        Val lobj = cgExpr(lenRecv)

        CG_CHAIN_RECV = lsavedRecv
        arr[Node] lpendE = []
        arr[Val] lpendV = []
        if lnested == false {
            lpendE = CG_PEND_E
            lpendV = CG_PEND_V
        }
        CG_PEND_E = lsavedE
        CG_PEND_V = lsavedV
        if CG_STUCK { return none }
        // A NESTED `.length` frame has no decision to make and makes
        // none -- it releases nothing at all, exactly as the original
        // does when its own park comes back as "not mine".
        return cgLengthOf(e, lobj, lpendE, lpendV, lnested == false)
    }
    Val obj = cgExpr(childOf(e, 'obj'))
    if CG_STUCK { return none }
    return cgIndexRead(e, obj)
}

// The one reader of the process environment. The result is NOT an
// owning text: festina_getenv hands back a pointer into the
// environment block rather than a fresh buffer, so a binding copies it
// and nothing ever frees what came back.
Val func cgEnvironmentGet(e:Node, computed:bool) {
    Val none
    text key = ''
    if computed {
        Val k = cgExprExpecting(childOf(e, 'prop'), 'text', '')
        if CG_STUCK { return none }
        key = k.v
    } else {
        key = cgStringConst(rawText(e, 'prop'))
    }
    text out = cgTmp()
    cgOut(`  ${out} = call ptr @festina_getenv(ptr ${key})`)
    return cgVal(out, 'ptr', 'text')
}

// Numbers and bools only. A text ternary owns its value inside each
// arm -- observed once, in one program -- and one observation of a
// two-branch construct is not enough to port from, so it reports
// unported rather than being generalized from a single sample.
Val func cgTernary(e:Node) {
    Val none
    Val c = cgExpr(childOf(e, 'test'))
    if CG_STUCK { return none }
    if c.fty != 'bool' {
        cgUnported(`ternary condition of type ${c.fty}`)
        return none
    }
    text cond = cgTmp()
    cgOut(`  ${cond} = icmp ne i8 ${c.v}, 0`)
    text thenL = cgLabel('tern.then')
    text elseL = cgLabel('tern.else')
    text endL = cgLabel('tern.end')
    cgOut(`  br i1 ${cond}, label %${thenL}, label %${elseL}`)

    // claude.md #173: a null branch takes its type from the OTHER one,
    // so when the CONSEQUENT is null the two arms are emitted in the
    // opposite order -- there is nothing to emit for a null until the
    // type is known. Observable whenever the non-null arm has effects.
    Node consN = childOf(e, 'cons')
    Node altN = childOf(e, 'alt')
    bool consNull = consN.kind == 'NullLit'
    bool altNull = altN.kind == 'NullLit'
    Val a
    Val b
    text thenPred = ''
    text elsePred = ''
    if consNull && altNull == false {
        cgBlockLabel(elseL)
        b = cgExpr(altN)
        if CG_STUCK { return none }
        b = cgOwnTernaryBranch(b, altN)
        elsePred = CG_BLOCK
        cgOut(`  br label %${endL}`)
        cgBlockLabel(thenL)
        a = cgExprExpecting(consN, b.fty, cgRelKeyVal(b))
        if CG_STUCK { return none }
        thenPred = CG_BLOCK
        cgOut(`  br label %${endL}`)
    } else {
        cgBlockLabel(thenL)
        a = cgExpr(consN)
        if CG_STUCK { return none }
        a = cgOwnTernaryBranch(a, consN)
        thenPred = CG_BLOCK
        cgOut(`  br label %${endL}`)
        cgBlockLabel(elseL)
        if altNull {
            b = cgExprExpecting(altN, a.fty, cgRelKeyVal(a))
        } else {
            b = cgExpr(altN)
            if CG_STUCK { return none }
            b = cgOwnTernaryBranch(b, altN)
        }
        if CG_STUCK { return none }
        elsePred = CG_BLOCK
        cgOut(`  br label %${endL}`)
    }
    cgBlockLabel(endL)
    Val shape = a
    if consNull { shape = b }
    if cgLtyOf(shape.fty) == '' {
        cgUnported(`ternary of type ${shape.fty}`)
        return none
    }
    text out = cgTmp()
    cgOut(`  ${out} = phi ${cgLtyOf(shape.fty)} [ ${a.v}, %${thenPred} ], [ ${b.v}, %${elsePred} ]`)
    if shape.fty == 'struct' { return cgStructVal(out, shape.sname) }
    if shape.fty == 'arr' { return cgArrVal(out, shape.ety) }
    if shape.fty == 'map' { return cgMapVal(out, shape.ety) }
    return cgVal(out, cgLtyOf(shape.fty), shape.fty)
}

// claude.md #173: a ternary ARM is normalized to something genuinely
// owned before the phi, rather than the whole ternary being treated as
// aliasing afterwards. The old rule was right only when BOTH arms were
// aliasing, and silently leaked the moment either was fresh: the
// caller copied or retained the result exactly once whichever arm
// ran, so a fresh arm's own correct ownership got an extra claim with
// nothing to balance it. Found by a sanitizer, not by inspection.
Val func cgOwnTernaryBranch(v:Val, src:Node) {
    if v.fty == 'text' {
        if cgOwnsText(src, v) == false {
            text owned = cgTmp()
            cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${v.v})`)
            Val o = cgVal(owned, 'ptr', 'text')
            o.fresh = true
            return o
        }
        return v
    }
    if cgIsRefcounted(v.fty) {
        if cgOwnsRefcounted(src, v) == false {
            cgOut(`  call void @festina_retain(ptr ${v.v})`)
        }
    }
    return v
}

// claude.md #114's implicit `.toText()`: what a non-text value becomes
// inside `${...}` or `log()`. int/float/bool only here --
// struct/arr/map render through a generated JSON walk, `blob` and
// `ascii` through their own runtime conversions, and img/aud/thread are
// compile errors in the original rather than conversions.
//
// A `text` value is returned UNCHANGED, and that is load-bearing: the
// caller distinguishes a piece it must free from one it must not by
// asking whether the source expression owns it, and a conversion would
// make every piece owned.
Val func cgToText(a:Val) {
    Val none
    if a.fty == 'text' { return a }
    text out = cgTmp()
    if a.fty == 'int' {
        cgOut(`  ${out} = call ptr @festina_str_from_int(i64 ${a.v})`)
        return cgVal(out, 'ptr', 'text')
    }
    if a.fty == 'float' {
        cgOut(`  ${out} = call ptr @festina_str_from_float(double ${a.v})`)
        return cgVal(out, 'ptr', 'text')
    }
    if a.fty == 'bool' {
        cgOut(`  ${out} = call ptr @festina_str_from_bool(i8 ${a.v})`)
        return cgVal(out, 'ptr', 'text')
    }
    // claude.md #256: the characters, as a fresh text buffer -- always
    // total, since every ascii byte is a valid single-byte UTF-8 code
    // point. This is also what ascii.toText() compiles to, and the two
    // must not disagree.
    if a.fty == 'ascii' {
        cgOut(`  ${out} = call ptr @festina_ascii_to_text(ptr ${a.v})`)
        return cgVal(out, 'ptr', 'text')
    }
    // claude.md #114: a struct, a row or a container renders as JSON,
    // through the walker generated for its own type. The builder is a
    // runtime value that owns its buffer until it is finished, which is
    // what makes the recursive append cheap: one allocation for the
    // whole rendering rather than one per piece.
    //
    // A row is keyed by its TABLE NAME, spelled bare exactly as a
    // struct name is -- the two share one namespace, so the key cannot
    // collide, and TBL_COLS is what tells the walker which shape it is
    // generating for.
    if a.fty == 'struct' || a.fty == 'table' || a.fty == 'arr' || a.fty == 'map' {
        text key = cgRelKeyVal(a)
        if a.fty == 'arr' || a.fty == 'map' { key = cgTypeKey(a.fty, key) }
        text fn = cgJsonFn(key)
        text sb = cgTmp()
        cgOut(`  ${sb} = call ptr @festina_sb_new()`)
        cgOut(`  call void ${fn}(ptr ${a.v}, ptr ${sb}, i64 0)`)
        cgOut(`  ${out} = call ptr @festina_sb_finish(ptr ${sb})`)
        return cgVal(out, 'ptr', 'text')
    }
    // claude.md #115: a blob renders its CONTENTS, which is exactly
    // what its explicit toText() does -- the two must not disagree.
    if a.fty == 'blob' {
        cgOut(`  ${out} = call ptr @festina_blob_to_text(ptr ${a.v})`)
        return cgVal(out, 'ptr', 'text')
    }
    cgUnported(`interpolation of ${a.fty}`)
    return none
}

// A template literal: alternating literal parts and interpolations,
// folded left to right with @festina_str_concat.
//
// Three details, all of them observable in the output:
//
//   1. **An EMPTY literal part emits no concat at all.** `` `${x}` ``
//      has an empty leading AND trailing part, and `` `${a}${b}` `` an
//      empty one between them; concatenating with "" allocates and
//      copies for nothing. Emitting those calls would double the
//      concat count for the commonest template shape.
//   2. **Every intermediate buffer is freed the moment the next
//      concat has copied out of it.** claude.md #83: concat mallocs a
//      fresh buffer and leaves both operands alone, so a chain leaks
//      every intermediate otherwise. `resultOwned`/`pieceOwned` track
//      whether the pointer in hand is a buffer THIS template allocated
//      -- a `@.str.N` constant or another binding's buffer must never
//      be freed here.
//   3. **The result is always a fresh buffer.** A bare `` `${name}` ``
//      concatenates nothing and would otherwise hand back `name`'s own
//      pointer, indistinguishable from it, so freeing either would
//      leave the other dangling. That case alone takes a
//      festina_text_own copy on the way out.
//
// `exprs` is never empty -- the parser builds a TemplateLit only once
// at least one `${...}` is seen, and a template with none is a plain
// StringLit -- so the loop always runs and `result` is always set.
//
// festina/codegen.py also releases an interpolated value the template
// OWNS (claude.md #192): `` `${make()}` `` renders a fresh container to
// text and then must release the container itself. That call is a
// no-op for int/float/bool/text, which is all cgToText accepts, so it
// has no port here yet -- and must arrive with container interpolation
// rather than after it.
Val func cgTemplate(e:Node) {
    Val none
    arr[Node] parts = listOf(e, 'parts')
    arr[Node] exprs = listOf(e, 'exprs')

    text result = ''
    bool resultOwned = false
    if parts.length > 0 {
        text head = rawText(parts[0], 'v')
        if head != '' { result = cgStringConst(head) }
    }

    int i = 0
    while i < exprs.length {
        Val a = cgExpr(exprs[i])
        if CG_STUCK { return none }
        bool pieceOwned = a.fty != 'text'
        if a.fty == 'text' {
            // The VALUE can own a buffer its own node does not -- a
            // text field read through an owning base was copied out
            // (claude.md #117) -- so the value is asked first.
            pieceOwned = a.fresh
            if pieceOwned == false { pieceOwned = cgOwnsText(exprs[i], a) }
        }
        Val piece = cgToText(a)
        if CG_STUCK { return none }

        if result == '' {
            result = piece.v
            resultOwned = pieceOwned
        } else {
            text out = cgTmp()
            cgOut(`  ${out} = call ptr @festina_str_concat(ptr ${result}, ptr ${piece.v})`)
            if resultOwned { cgOut(`  call void @free(ptr ${result})`) }
            if pieceOwned { cgOut(`  call void @free(ptr ${piece.v})`) }
            result = out
            resultOwned = true
        }

        text tail = ''
        if i + 1 < parts.length { tail = rawText(parts[i + 1], 'v') }
        if tail != '' {
            text ts = cgStringConst(tail)
            text out2 = cgTmp()
            cgOut(`  ${out2} = call ptr @festina_str_concat(ptr ${result}, ptr ${ts})`)
            if resultOwned { cgOut(`  call void @free(ptr ${result})`) }
            result = out2
            resultOwned = true
        }
        i++
    }

    if resultOwned == false {
        text owned = cgTmp()
        cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${result})`)
        result = owned
    }
    return cgVal(result, 'ptr', 'text')
}

Val func cgUnary(e:Node) {
    Val none
    Val v = cgExpr(childOf(e, 'operand'))
    if CG_STUCK { return none }
    text op = rawText(e, 'op')

    if op == '-' {
        if v.fty == 'int' {
            text out = cgTmp()
            cgOut(`  ${out} = sub i64 0, ${v.v}`)
            return cgVal(out, 'i64', 'int')
        }
        if v.fty == 'float' {
            text out = cgTmp()
            cgOut(`  ${out} = fneg double ${v.v}`)
            return cgVal(out, 'double', 'float')
        }
        cgUnported(`unary - on ${v.fty}`)
        return none
    }

    if op == '~' {
        // claude.md #327: LLVM has no `not` instruction -- the
        // canonical spelling of a bitwise complement is xor against
        // all-ones, which is exactly what `~x == -x - 1` means for a
        // two's-complement int.
        if v.fty != 'int' {
            cgUnported(`unary ~ on ${v.fty}`)
            return none
        }
        text nout = cgTmp()
        cgOut(`  ${nout} = xor i64 ${v.v}, -1`)
        return cgVal(nout, 'i64', 'int')
    }

    if op == '!' {
        if v.fty != 'bool' {
            cgUnported(`unary ! on ${v.fty}`)
            return none
        }
        // The result temp is taken before the two intermediates, the
        // same inversion the comparison path has: LLVM's xor works on
        // a genuine i1, so the i8 the language uses for bool is a zext
        // of it rather than the thing itself.
        text out = cgTmp()
        text cond = cgTmp()
        text notted = cgTmp()
        cgOut(`  ${cond} = icmp ne i8 ${v.v}, 0`)
        cgOut(`  ${notted} = xor i1 ${cond}, 1`)
        cgOut(`  ${out} = zext i1 ${notted} to i8`)
        return cgVal(out, 'i8', 'bool')
    }

    cgUnported(`unary ${op}`)
    return none
}

// claude.md #327: `a << b` / `a >> b`, with §8.3's out-of-range rule.
//
// `shl`/`ashr` are UNDEFINED when the count is negative or at least the
// operand's width, so a count outside 0..63 cannot be handed to the
// instruction and cannot be trusted to do anything in particular if it
// is. §8.3 answers null there, on the same "test, don't fail" rule
// division by zero already follows -- one compare and a branch, exactly
// what division already pays.
//
// A LITERAL count in range costs none of that, and that is not an
// optimization for its own sake: packing and unpacking a value is the
// whole reason these operators exist, every shift in that code is by a
// constant, and a single instruction is what asking for them asked for.
//
// `>>` is ARITHMETIC, because `int` is signed. A logical shift on a
// signed 64-bit type has no meaning this language picks; masking
// afterwards spells it.
Val func cgShift(op:text, lv:text, rv:text, rn:Node) {
    text ins = 'shl'
    if op == '>>' { ins = 'ashr' }
    if cgIsSmallIntLiteral(rn) {
        text sout = cgTmp()
        cgOut(`  ${sout} = ${ins} i64 ${lv}, ${rv}`)
        return cgVal(sout, 'i64', 'int')
    }
    text inRange = cgTmp()
    // One UNSIGNED compare does both halves: a negative count
    // reinterpreted as u64 is enormous, so `ult 64` rejects it too.
    cgOut(`  ${inRange} = icmp ult i64 ${rv}, 64`)
    text okL = cgLabel('shift.ok')
    text badL = cgLabel('shift.bad')
    text endL = cgLabel('shift.end')
    cgOut(`  br i1 ${inRange}, label %${okL}, label %${badL}`)
    cgBlockLabel(okL)
    text shifted = cgTmp()
    cgOut(`  ${shifted} = ${ins} i64 ${lv}, ${rv}`)
    text okPred = CG_BLOCK
    cgOut(`  br label %${endL}`)
    cgBlockLabel(badL)
    text badPred = CG_BLOCK
    cgOut(`  br label %${endL}`)
    cgBlockLabel(endL)
    text sout2 = cgTmp()
    cgOut(`  ${sout2} = phi i64 [ ${shifted}, %${okPred} ], [ ${cgNullValue('int')}, %${badPred} ]`)
    return cgVal(sout2, 'i64', 'int')
}

// A NumberLit with no fractional part whose value is a shift count the
// instruction can take as it stands.
bool func cgIsSmallIntLiteral(n:Node) {
    if n == null { return false }
    if n.kind != 'NumberLit' { return false }
    text raw = fieldOf(n, 'value').raw
    int i = 0
    while i < raw.length {
        if raw.charCodeAt(i) == 46 { return false }
        i++
    }
    int v = raw.toInt()
    if v == null { return false }
    return v >= 0 && v <= 63
}

Val func cgDivMod(op:text, lv:text, rv:text, asFloat:bool) {
    text ty = 'i64'
    text zero = '0'
    text sentinel = '-9223372036854775808'
    if asFloat {
        ty = 'double'
        zero = '0.0'
        // The float null sentinel is a quiet NaN (see the module
        // docstring in festina/codegen.py on null encodings).
        sentinel = '0x7FF8000000000000'
    }
    text isZero = cgTmp()
    if asFloat { cgOut(`  ${isZero} = fcmp oeq ${ty} ${rv}, ${zero}`) }
    else { cgOut(`  ${isZero} = icmp eq ${ty} ${rv}, ${zero}`) }
    text zeroL = cgLabel('divzero')
    text nonzeroL = cgLabel('divnonzero')
    text endL = cgLabel('divend')
    cgOut(`  br i1 ${isZero}, label %${zeroL}, label %${nonzeroL}`)
    cgBlockLabel(zeroL)
    text zeroPred = CG_BLOCK
    cgOut(`  br label %${endL}`)
    cgBlockLabel(nonzeroL)
    text res = cgTmp()
    text ins = 'srem'
    if op == '/' { ins = 'fdiv' }
    else {
        if asFloat { ins = 'frem' }
    }
    cgOut(`  ${res} = ${ins} ${ty} ${lv}, ${rv}`)
    text nonzeroPred = CG_BLOCK
    cgOut(`  br label %${endL}`)
    cgBlockLabel(endL)
    text out = cgTmp()
    cgOut(`  ${out} = phi ${ty} [ ${sentinel}, %${zeroPred} ], [ ${res}, %${nonzeroPred} ]`)
    if asFloat { return cgVal(out, 'double', 'float') }
    return cgVal(out, 'i64', 'int')
}

// `&&` and `||`, short-circuiting through real blocks and joining with
// a phi.
//
// The labels are allocated rhs, end, START -- in that order, not in the
// order they are emitted. Taking them in emission order would number
// every one of them differently and change nothing else, which is the
// kind of difference that looks like a mystery until you read the
// original's own sequence of label() calls.
Val func cgLogical(e:Node) {
    Val none
    Val l = cgExpr(childOf(e, 'left'))
    if CG_STUCK { return none }
    if l.fty != 'bool' {
        cgUnported(`logical operator on ${l.fty}`)
        return none
    }
    text cond = cgTmp()
    cgOut(`  ${cond} = icmp ne i8 ${l.v}, 0`)
    text rhsL = cgLabel('logic.rhs')
    text endL = cgLabel('logic.end')
    text startL = cgLabel('logic.start')
    cgOut(`  br label %${startL}`)
    cgBlockLabel(startL)
    if rawText(e, 'op') == '&&' {
        cgOut(`  br i1 ${cond}, label %${rhsL}, label %${endL}`)
    } else {
        cgOut(`  br i1 ${cond}, label %${endL}, label %${rhsL}`)
    }
    cgBlockLabel(rhsL)
    Val r = cgExpr(childOf(e, 'right'))
    if CG_STUCK { return none }
    if r.fty != 'bool' {
        cgUnported(`logical operator on ${r.fty}`)
        return none
    }
    text rhsPred = CG_BLOCK
    cgOut(`  br label %${endL}`)
    cgBlockLabel(endL)
    text out = cgTmp()
    // The left edge always leaves startL, which is why startL exists at
    // all -- evaluating the left operand may have opened blocks of its
    // own, but this branch is emitted from a block the generator
    // controls. The right edge is wherever the right operand finished.
    cgOut(`  ${out} = phi i8 [ ${l.v}, %${startL} ], [ ${r.v}, %${rhsPred} ]`)
    return cgVal(out, 'i8', 'bool')
}

// A call to a user-declared function. `wantValue` distinguishes an
// expression position from a bare statement, because a void call has no
// result temp to take.
// ---------------------------------------------------------------------
// Method calls.
//
// A call whose callee is a `Member` -- `x.f()`. Two unrelated things
// wear that shape: a METHOD on a value, whose receiver is emitted and
// handed to a runtime function, and a `Math.*` call, whose "receiver"
// is a namespace that is never emitted at all.
//
// The original distinguishes them by spelling: the identifier `Math`,
// with no check that it is unbound. A local named `Math` would still
// take the namespace path. Reproduced exactly rather than tidied --
// this port's job is to agree.

// claude.md #93: float -> float. LLVM has real intrinsics for most of
// these; the rest come straight from libm, which is on every link line
// already. Both are emitted identically, so the split is only about
// which name to use.
text func cgMathFloatFn(m:text) {
    if m == 'sqrt' { return 'llvm.sqrt.f64' }
    if m == 'sin' { return 'llvm.sin.f64' }
    if m == 'cos' { return 'llvm.cos.f64' }
    if m == 'exp' { return 'llvm.exp.f64' }
    if m == 'log' { return 'llvm.log.f64' }
    if m == 'log2' { return 'llvm.log2.f64' }
    if m == 'log10' { return 'llvm.log10.f64' }
    if m == 'abs' { return 'llvm.fabs.f64' }
    if m == 'tan' { return 'tan' }
    if m == 'asin' { return 'asin' }
    if m == 'acos' { return 'acos' }
    if m == 'atan' { return 'atan' }
    return ''
}

text func cgMathFloat2Fn(m:text) {
    if m == 'pow' { return 'llvm.pow.f64' }
    if m == 'min' { return 'llvm.minnum.f64' }
    if m == 'max' { return 'llvm.maxnum.f64' }
    if m == 'atan2' { return 'atan2' }
    return ''
}

text func cgMathIntrinsic(m:text) {
    if m == 'floor' { return 'llvm.floor.f64' }
    if m == 'ceil' { return 'llvm.ceil.f64' }
    if m == 'round' { return 'llvm.round.f64' }
    if m == 'trunc' { return 'llvm.trunc.f64' }
    return ''
}

// claude.md #102: a double to an i64 without the undefined behaviour a
// bare `fptosi` has. `fptosi` is genuinely undefined for a NaN, an
// infinity, or anything outside i64's range -- not "some unspecified
// integer" -- so the three cases are tested for and answered with the
// int null, the same claim claude.md #57 already makes for division by
// zero. The conversion itself uses the saturating intrinsic, which is
// fully defined, so no UB is left anywhere for the optimizer to fold
// two identical sites differently.
text func cgFloatToInt(v:text) {
    text isNan = cgTmp()
    cgOut(`  ${isNan} = fcmp uno double ${v}, ${v}`)
    text hi = cgTmp()
    cgOut(`  ${hi} = fcmp oge double ${v}, 0x43E0000000000000`)
    text lo = cgTmp()
    cgOut(`  ${lo} = fcmp olt double ${v}, 0xC3E0000000000000`)
    text oor = cgTmp()
    cgOut(`  ${oor} = or i1 ${hi}, ${lo}`)
    text bad = cgTmp()
    cgOut(`  ${bad} = or i1 ${isNan}, ${oor}`)
    text conv = cgTmp()
    cgOut(`  ${conv} = call i64 @llvm.fptosi.sat.i64.f64(double ${v})`)
    text out = cgTmp()
    cgOut(`  ${out} = select i1 ${bad}, i64 -9223372036854775808, i64 ${conv}`)
    return out
}

bool func cgIsMathMethod(m:text) {
    if cgMathFloatFn(m) != '' { return true }
    if cgMathFloat2Fn(m) != '' { return true }
    if cgMathIntrinsic(m) != '' { return true }
    return m == 'random' || m == 'floorDiv'
}

Val func cgMathCall(e:Node, m:text) {
    Val none
    arr[Node] args = listOf(e, 'args')
    if cgMathFloatFn(m) != '' {
        Val a = cgExpr(args[0])
        if CG_STUCK { return none }
        text out = cgTmp()
        cgOut(`  ${out} = call double @${cgMathFloatFn(m)}(double ${a.v})`)
        return cgVal(out, 'double', 'float')
    }
    if cgMathFloat2Fn(m) != '' {
        Val a = cgExpr(args[0])
        if CG_STUCK { return none }
        Val b = cgExpr(args[1])
        if CG_STUCK { return none }
        text out = cgTmp()
        cgOut(`  ${out} = call double @${cgMathFloat2Fn(m)}(double ${a.v}, double ${b.v})`)
        return cgVal(out, 'double', 'float')
    }
    // claude.md #188: Math.floorDiv(a, b) -- floor rather than
    // truncation, so a negative quotient rounds away from zero. It
    // shares claude.md #57's by-zero convention (null, through real
    // control flow) rather than inventing a second one: sdiv and srem
    // by zero are undefined at the hardware level, so a `select` alone
    // would not do.
    if m == 'floorDiv' {
        Val a = cgExpr(args[0])
        if CG_STUCK { return none }
        Val b = cgExpr(args[1])
        if CG_STUCK { return none }
        text isZero = cgTmp()
        cgOut(`  ${isZero} = icmp eq i64 ${b.v}, 0`)
        text zeroL = cgLabel('floordivzero')
        text nonzeroL = cgLabel('floordivnonzero')
        text endL = cgLabel('floordivend')
        cgOut(`  br i1 ${isZero}, label %${zeroL}, label %${nonzeroL}`)
        cgBlockLabel(zeroL)
        text zeroPred = CG_BLOCK
        cgOut(`  br label %${endL}`)
        cgBlockLabel(nonzeroL)
        text q = cgTmp()
        cgOut(`  ${q} = sdiv i64 ${a.v}, ${b.v}`)
        text r2 = cgTmp()
        cgOut(`  ${r2} = srem i64 ${a.v}, ${b.v}`)
        text rNonzero = cgTmp()
        cgOut(`  ${rNonzero} = icmp ne i64 ${r2}, 0`)
        text rNeg = cgTmp()
        cgOut(`  ${rNeg} = icmp slt i64 ${r2}, 0`)
        text bNeg = cgTmp()
        cgOut(`  ${bNeg} = icmp slt i64 ${b.v}, 0`)
        text differ = cgTmp()
        cgOut(`  ${differ} = xor i1 ${rNeg}, ${bNeg}`)
        text adjust = cgTmp()
        cgOut(`  ${adjust} = and i1 ${rNonzero}, ${differ}`)
        text lower = cgTmp()
        cgOut(`  ${lower} = sub i64 ${q}, 1`)
        text picked = cgTmp()
        cgOut(`  ${picked} = select i1 ${adjust}, i64 ${lower}, i64 ${q}`)
        text nonzeroPred = CG_BLOCK
        cgOut(`  br label %${endL}`)
        cgBlockLabel(endL)
        text out = cgTmp()
        cgOut(`  ${out} = phi i64 [ -9223372036854775808, %${zeroPred} ], [ ${picked}, %${nonzeroPred} ]`)
        return cgVal(out, 'i64', 'int')
    }
    if m == 'random' {
        text out = cgTmp()
        cgOut(`  ${out} = call double @festina_random()`)
        return cgVal(out, 'double', 'float')
    }
    if cgMathIntrinsic(m) != '' {
        Val a = cgExpr(args[0])
        if CG_STUCK { return none }
        if a.fty != 'float' {
            cgUnported(`Math.${m}() of ${a.fty}`)
            return none
        }
        text rounded = cgTmp()
        cgOut(`  ${rounded} = call double @${cgMathIntrinsic(m)}(double ${a.v})`)
        return cgVal(cgFloatToInt(rounded), 'i64', 'int')
    }
    cgUnported(`Math.${m}()`)
    return none
}

// A method on a VALUE. The receiver is emitted first and, when it is a
// text the expression itself allocated, freed once the call has read
// it -- exactly what `.length` already does for the same reason.
// One drawing or transform call against an image's own surface. Split
// out of cgMethodCall because the receiver is already emitted by the
// time this runs -- the same four drawing names are canvas builtins
// when called bare, and only the receiver's type tells the two apart.
//
// Every form is picked purely by ARGUMENT COUNT, exactly as the
// canvas-level ones are: a trailing `color` overrides the current fill
// for this call alone, and semantic analysis has already confirmed
// that exactly one form matches.
Val func cgImageMethod(e:Node, m:text, args:arr[Node], recv:Node, obj:Val) {
    Val none
    CG_USES_GRAPHICS_CODE = true
    if m == 'drawRect' || m == 'drawPixel' || m == 'drawCircle' {
        int plain = 4
        if m == 'drawCircle' { plain = 3 }
        if m == 'drawPixel' { plain = 2 }
        // cgSnakeOf already turns `drawRect` into `draw_rect`, so the
        // prefix stops at `festina_image_` -- spelling it
        // `festina_image_draw_` gives `festina_image_draw_draw_rect`.
        text fn = `festina_image_${cgSnakeOf(m)}`
        int extra = args.length - plain
        if extra == 1 { fn = fn + '_color' }
        else if extra == 2 { fn = fn + '_colors' }
        else if extra != 0 {
            cgUnported(`.${m}() with ${args.length} arguments`)
            return none
        }
        text joined = ''
        int i = 0
        while i < args.length {
            text want = 'int'
            // The trailing arguments past the plain form are colours,
            // which are i64-shaped too but resolve from a literal.
            if i >= plain { want = 'color' }
            Val av = cgExprExpecting(args[i], want, '')
            if CG_STUCK { return none }
            joined = joined + `, i64 ${av.v}`
            i++
        }
        cgOut(`  call void @${fn}(ptr ${obj.v}${joined})`)
        cgReleaseOwnedReceiver(recv, obj)
        return cgVal('0', 'void', 'void')
    }
    if m == 'drawText' {
        if args.length != 3 {
            cgUnported(`.drawText() with ${args.length} arguments`)
            return none
        }
        Val tv = cgExprExpecting(args[0], 'text', '')
        if CG_STUCK { return none }
        Val xv = cgExprExpecting(args[1], 'int', '')
        if CG_STUCK { return none }
        Val yv = cgExprExpecting(args[2], 'int', '')
        if CG_STUCK { return none }
        cgOut(`  call void @festina_image_draw_text(ptr ${obj.v}, ptr ${tv.v}, i64 ${xv.v}, i64 ${yv.v})`)
        cgFreeTextTemp(args[0], tv)
        cgReleaseOwnedReceiver(recv, obj)
        return cgVal('0', 'void', 'void')
    }
    // The table-driven ones. Each entry lists every arity it accepts,
    // because several of these name a different runtime function per
    // argument count rather than one function with optional trailing
    // arguments.
    arr[text] forms = CG_IMAGE_OPS[m].split(';')
    Node srcNode = null
    Val srcVal
    int fi = 0
    while fi < forms.length {
        arr[text] spec = forms[fi].split(':')
        if spec[0].toInt() == args.length {
            arr[text] ltys = []
            if spec[2] != '' { ltys = spec[2].split(',') }
            text joined2 = ''
            int q = 0
            while q < args.length {
                text want2 = 'int'
                if ltys[q] == 'double' { want2 = 'float' }
                if ltys[q] == 'ptr' { want2 = 'img' }
                Val av2 = cgExprExpecting(args[q], want2, '')
                if CG_STUCK { return none }
                joined2 = joined2 + `, ${ltys[q]} ${av2.v}`
                if ltys[q] == 'ptr' {
                    // Parked, not released here: an owning SOURCE is
                    // done with once PAINTED, and releasing it inside
                    // the argument loop would emit the free before the
                    // call that reads it.
                    srcNode = args[q]
                    srcVal = av2
                }
                q++
            }
            cgOut(`  call void @${spec[1]}(ptr ${obj.v}${joined2})`)
            if srcNode != null {
                // An owning source -- a blankImage() result passed
                // straight in -- gets the same release an owning
                // receiver does, and in the same place.
                cgReleaseOwnedReceiver(srcNode, srcVal)
            }
            cgReleaseOwnedReceiver(recv, obj)
            return cgVal('0', 'void', 'void')
        }
        fi++
    }
    cgUnported(`.${m}() with ${args.length} arguments`)
    return none
}

// drawRect -> draw_rect. Only the three drawing names go through this,
// so a single capital is all it ever has to find.
text func cgSnakeOf(m:text) {
    text out = ''
    int i = 0
    while i < m.length {
        int code = m.charCodeAt(i)
        if code >= 65 && code <= 90 {
            out = out + '_' + (code + 32).toChar()
        } else {
            out = out + code.toChar()
        }
        i++
    }
    return out
}

    // claude.md #328: the eight text methods, all one shape -- emit
    // the receiver, emit the arguments, call, then free exactly what
    // this call site allocated. `text` is copy-managed rather than
    // refcounted, so the receiver and every text argument go through
    // cgFreeTextTemp, which frees only what the expression itself owned
    // and leaves a borrowed binding alone.
    //
    // The receiver is freed AFTER the arguments are emitted. An
    // argument expression can be arbitrary, and freeing the receiver
    // first would leave the call reading a buffer this site had already
    // released -- the mistake decisions.md #321 made for drawImage and
    // had to fix, so it is written down rather than rediscovered.
Val func cgTextMethodCall(m:text, recv:Node, r:Val, args:arr[Node]) {
    Val none
        arr[text] spec = TEXT_M_FN[m].split('|')
        text kinds = spec[2]
        text joined = ''
        arr[Node] tArgNodes = []
        arr[Val] tArgVals = []
        int ai = 0
        while ai < kinds.length {
            text kind = 'i64'
            if kinds.charCodeAt(ai) == 112 { kind = 'ptr' }
            if ai < args.length {
                Val av = cgExpr(args[ai])
                if CG_STUCK { return none }
                if kind == 'ptr' {
                    if av.fty != 'text' {
                        cgUnported(`.${m}() argument of type ${av.fty}`)
                        return none
                    }
                    tArgNodes.push(args[ai])
                    tArgVals.push(av)
                }
                joined = joined + `, ${kind} ${av.v}`
            } else {
                // The one optional argument in the set -- indexOf's
                // `from`, defaulting to 0.
                joined = joined + `, ${kind} 0`
            }
            ai++
        }
        text mout = cgTmp()
        cgOut(`  ${mout} = call ${spec[1]} @${spec[0]}(ptr ${r.v}${joined})`)
        int fi = 0
        while fi < tArgNodes.length {
            cgFreeTextTemp(tArgNodes[fi], tArgVals[fi])
            fi++
        }
        cgFreeTextTemp(recv, r)
        return cgVal(mout, spec[1], spec[3])
    }

Val func cgMethodCall(e:Node, callee:Node) {
    Val none
    text m = rawText(callee, 'prop')
    Node recv = childOf(callee, 'obj')
    arr[Node] args = listOf(e, 'args')

    // claude.md #151/#162/#164: `.send()`, on a request or on a socket,
    // and the request's other fixed-shape methods.
    //
    // `send` is checked before the receiver is emitted because its own
    // receiver may be a bare `{...}` -- `{...}.send()`, which is also
    // what the `http {...}` statement form desugars to. A map literal
    // has no meaning of its own in an expression position, so the
    // generic emitter below could not build one.
    if m == 'send' {
        return cgHttpSend(e, recv, args)
    }
    if m == 'ok' || m == 'redirect' || m == 'upgrade'
            || m == 'toBlob' || m == 'toImg' || m == 'toAud' {
        Val hv = cgExpr(recv)
        if CG_STUCK { return none }
        if hv.fty == 'http' { return cgHttpMethod(m, recv, hv, args) }
        cgUnported(`.${m}() on ${hv.fty}`)
        return none
    }
    // claude.md #165/#171: `'path'.callback(fn)` -- a background load
    // that answers by CALLING fn, on main, once the bytes are in. Which
    // of the three loaders runs is decided by fn's own parameter type,
    // not by anything about the path, because the path is just a text
    // either way.
    if m == 'callback' {
        Val cbObj = cgExpr(recv)
        if CG_STUCK { return none }
        if cbObj.fty == 'text' {
            if args.length != 1 {
                cgUnported(`.callback() with ${args.length} arguments`)
                return none
            }
            Val fnv = cgExpr(args[0])
            if CG_STUCK { return none }
            if fnv.fty != 'func' {
                cgUnported(`.callback() with a ${fnv.fty} argument`)
                return none
            }
            arr[text] cbps = cgSigParams(fnv.ety)
            if cbps.length != 1 {
                cgUnported('.callback() with a handler of the wrong arity')
                return none
            }
            CG_USES_ASYNC_IO = true
            text resF = cgSigFty(cbps[0])
            text dfn = 'festina_blob_load_dispatch'
            if resF == 'img' {
                CG_USES_GRAPHICS_CODE = true
                dfn = 'festina_image_load_dispatch'
            } else if resF == 'aud' {
                CG_USES_AUDIO = true
                dfn = 'festina_audio_load_dispatch'
            } else if resF != 'blob' {
                cgUnported(`.callback() answering a ${resF}`)
                return none
            }
            text cbout = cgTmp()
            cgOut(`  ${cbout} = call ptr @${dfn}(ptr ${cbObj.v}, ptr ${fnv.v})`)
            cgFreeTextTemp(recv, cbObj)
            return cgVal(cbout, 'ptr', resF)
        }
        cgUnported(`.callback() on ${cbObj.fty}`)
        return none
    }
    if m == 'close' {
        Val sv = cgExpr(recv)
        if CG_STUCK { return none }
        if sv.fty == 'socket' {
            CG_USES_HTTP = true
            cgOut(`  call void @festina_socket_close(ptr ${sv.v})`)
            cgReleaseOwnedReceiver(recv, sv)
            return cgVal('0', 'void', 'void')
        }
        cgUnported(`.close() on ${sv.fty}`)
        return none
    }

    // claude.md #150: a LITERAL receiver is parsed at compile time, so
    // `'42'.toInt()` costs the compiled program nothing at all. The
    // fold and the runtime function must agree exactly; they do here
    // because `festina_text_to_int` is itself what evaluates this
    // `.toInt()` while the port is running.
    // claude.md #134/#234: a drawing or transform METHOD on an img.
    // The receiver decides: the same four names are canvas builtins
    // when called bare, so this only claims them once the receiver has
    // been emitted and turns out to be an image.
    // claude.md #38/#99/#109: a clip's own playback. play/playLoop
    // differ only in a flag the one runtime entry point already takes,
    // and both RETURN the channel they were given so a caller can stop
    // that voice specifically.
    if m == 'play' || m == 'playLoop' || m == 'stop' || m == 'isPlaying' {
        Val av = cgExpr(recv)
        if CG_STUCK { return none }
        if av.fty == 'aud' {
            CG_USES_AUDIO = true
            if m == 'stop' {
                cgOut(`  call void @festina_audio_stop_clip(ptr ${av.v})`)
                return cgVal('0', 'void', 'void')
            }
            if m == 'isPlaying' {
                text iout2 = cgTmp()
                cgOut(`  ${iout2} = call i8 @festina_audio_is_playing(ptr ${av.v})`)
                return cgVal(iout2, 'i8', 'bool')
            }
            // An explicit channel, or the runtime's own choice. The
            // constant passed when there is none is never read -- the
            // flag beside it says so -- but a real one rather than
            // undef keeps the IR readable and trivially verifiable.
            text chan2 = '0'
            text explicit = '0'
            if args.length == 1 {
                Val cv3 = cgExprExpecting(args[0], 'int', '')
                if CG_STUCK { return none }
                chan2 = cv3.v
                explicit = '1'
            } else if args.length != 0 {
                cgUnported(`.${m}() with ${args.length} arguments`)
                return none
            }
            text looping = '0'
            if m == 'playLoop' { looping = '1' }
            text plout = cgTmp()
            cgOut(`  ${plout} = call i64 @festina_audio_play_on(ptr ${av.v}, i64 ${chan2}, i8 ${explicit}, i8 ${looping})`)
            return cgVal(plout, 'i64', 'int')
        }
        cgUnported(`.${m}() on ${av.fty}`)
        return none
    }
    // claude.md #185: a CLIP is an independent new surface rather than
    // a view into the receiver, which is what lets an owning receiver
    // be released the moment it has been read.
    if m == 'clip' || m == 'resize' || m == 'getPixelColor' {
        Val cimg = cgExpr(recv)
        if CG_STUCK { return none }
        if cimg.fty == 'img' {
            arr[text] cvals = []
            int ci2 = 0
            while ci2 < args.length {
                Val cav = cgExprExpecting(args[ci2], 'int', '')
                if CG_STUCK { return none }
                cvals.push(cav.v)
                ci2++
            }
            CG_USES_GRAPHICS_CODE = true
            if m == 'clip' {
                if args.length != 4 {
                    cgUnported(`.clip() with ${args.length} arguments`)
                    return none
                }
                text clout = cgTmp()
                cgOut(`  ${clout} = call ptr @festina_image_clip(ptr ${cimg.v}, i64 ${cvals[0]}, i64 ${cvals[1]}, i64 ${cvals[2]}, i64 ${cvals[3]})`)
                cgReleaseOwnedReceiver(recv, cimg)
                Val clres = cgVal(clout, 'ptr', 'img')
                clres.fresh = true
                return clres
            }
            if m == 'getPixelColor' {
                if args.length != 2 {
                    cgUnported(`.getPixelColor() with ${args.length} arguments`)
                    return none
                }
                text gpout = cgTmp()
                cgOut(`  ${gpout} = call i64 @festina_image_get_pixel_color(ptr ${cimg.v}, i64 ${cvals[0]}, i64 ${cvals[1]})`)
                cgReleaseOwnedReceiver(recv, cimg)
                return cgVal(gpout, 'i64', 'color')
            }
            if args.length != 2 {
                cgUnported(`.resize() with ${args.length} arguments`)
                return none
            }
            cgOut(`  call void @festina_image_resize(ptr ${cimg.v}, i64 ${cvals[0]}, i64 ${cvals[1]})`)
            cgReleaseOwnedReceiver(recv, cimg)
            return cgVal('0', 'void', 'void')
        }
        cgUnported(`.${m}() on ${cimg.fty}`)
        return none
    }
    if CG_IMAGE_OPS[m] != null || m == 'drawRect' || m == 'drawPixel'
            || m == 'drawCircle' || m == 'drawText' {
        Val imgRecv = cgExpr(recv)
        if CG_STUCK { return none }
        if imgRecv.fty == 'img' { return cgImageMethod(e, m, args, recv, imgRecv) }
        cgUnported(`.${m}() on ${imgRecv.fty}`)
        return none
    }
    if m == 'toInt' && args.length == 0 && recv.kind == 'StringLit' {
        return cgVal(`${rawText(recv, 'value').toInt()}`, 'i64', 'int')
    }

    // claude.md #96: push/pop/shift/unshift. The runtime moves elements
    // by BYTES with the element size passed in, so one set of helpers
    // covers every arr[T]; what happens HERE is the ownership half, and
    // it is the rule `xs[i] = v` already follows. Without it,
    // `xs.push(s)` would leave the array and `s` sharing one buffer and
    // whichever was freed first would leave the other dangling.
    //
    // Nothing is released on REMOVAL: pop and shift hand the element
    // back, so ownership transfers rather than ending.
    // claude.md #96/#130: `.splice(start, count)` removes a run and
    // hands it back as a fresh array; `.splice(start, count, insertArr)`
    // is JavaScript's splice(start, deleteCount, ...items), with the
    // variadic items spelled as one arr[T] because this language has no
    // variadic parameters.
    //
    // The removed elements are NOT released: they are handed to the
    // returned array, so ownership transfers rather than ending --
    // exactly what pop and shift do with the one element they remove.
    if m == 'splice' {
        Val obj = cgExpr(recv)
        if CG_STUCK { return none }
        if obj.fty != 'arr' {
            cgUnported(`.splice() on ${obj.fty}`)
            return none
        }
        if cgStorableRefcounted('arr', obj.ety) == false {
            cgUnported(`.splice() on an array of ${obj.ety}`)
            return none
        }
        if args.length != 2 && args.length != 3 {
            cgUnported(`.splice() with ${args.length} arguments`)
            return none
        }
        text spElemLty = cgElemLty(obj.ety)
        text spSize = '8'
        if obj.ety == 'bool' { spSize = '1' }
        Val spStart = cgExprExpecting(args[0], 'int', '')
        if CG_STUCK { return none }
        Val spCount = cgExprExpecting(args[1], 'int', '')
        if CG_STUCK { return none }
        text dst = cgFreshHeader('%struct._FestinaArray')
        if args.length == 2 {
            cgOut(`  call void @festina_array_splice(ptr ${obj.v}, ptr ${cgArrayCapacityArg(obj)}, i64 ${spSize}, i64 ${spStart.v}, i64 ${spCount.v}, ptr ${dst})`)
            Val spr = cgArrVal(dst, obj.ety)
            spr.fresh = true
            return spr
        }
        Val ins = cgExprExpecting(args[2], 'arr', obj.ety)
        if CG_STUCK { return none }
        if ins.fty != 'arr' {
            cgUnported(`.splice() insert of type ${ins.fty}`)
            return none
        }
        text insLenP = cgTmp()
        cgOut(`  ${insLenP} = getelementptr %struct._FestinaArray, ptr ${ins.v}, i32 0, i32 0`)
        text insLen = cgTmp()
        cgOut(`  ${insLen} = load i64, ptr ${insLenP}`)
        text insDataP = cgTmp()
        cgOut(`  ${insDataP} = getelementptr %struct._FestinaArray, ptr ${ins.v}, i32 0, i32 1`)
        text insData = cgTmp()
        cgOut(`  ${insData} = load ptr, ptr ${insDataP}`)
        cgOut(`  call void @festina_array_splice_insert(ptr ${obj.v}, ptr ${cgArrayCapacityArg(obj)}, i64 ${spSize}, i64 ${spStart.v}, i64 ${spCount.v}, ptr ${insData}, i64 ${insLen}, ptr ${dst})`)
        // The call may have realloc'd this array's own data buffer, so
        // its pointer is reloaded AFTER it rather than reused.
        text nowP = cgTmp()
        cgOut(`  ${nowP} = getelementptr %struct._FestinaArray, ptr ${obj.v}, i32 0, i32 1`)
        text nowV = cgTmp()
        cgOut(`  ${nowV} = load ptr, ptr ${nowP}`)
        cgSpliceOwnRange(nowV, spElemLty, obj.ety, spStart.v, insLen)
        // The inserted array is read only for its raw BYTES and goes on
        // managing its own elements, so a receiver this expression owns
        // -- a literal, a call result -- is released here.
        if cgIsRefcounted('arr') {
            if cgIsOwningRefcountedSource(args[2]) {
                cgOut(`  call void ${cgReleaseFnFor('arr', obj.ety)}(ptr ${ins.v})`)
            }
        }
        Val spr2 = cgArrVal(dst, obj.ety)
        spr2.fresh = true
        return spr2
    }
    // claude.md #97: `xs.indexOf(needle)`. The needle is handed over BY
    // ADDRESS, so one runtime helper serves every element type: it
    // compares the raw eight-byte cell, which is right for a scalar and
    // is IDENTITY for a struct or a container, since aliases share a
    // pointer. Text is the exception the flag exists for -- two equal
    // strings are usually two different buffers, so the runtime
    // switches to a real comparison.
    //
    // No ownership work in either direction: the needle is only read,
    // and an index is not a reference.
    if m == 'indexOf' && args.length == 1 {
        Val ixObj = cgExpr(recv)
        if CG_STUCK { return none }
        if ixObj.fty == 'arr' {
            if cgStorableRefcounted('arr', ixObj.ety) == false {
                cgUnported(`.indexOf() on an array of ${ixObj.ety}`)
                return none
            }
            text ixLty = cgElemLty(ixObj.ety)
            text ixSize = '8'
            if ixObj.ety == 'bool' { ixSize = '1' }
            Val needle = cgExprExpectingElem(args[0], ixObj.ety)
            if CG_STUCK { return none }
            text ixSlot = cgTmp()
            cgOut(`  ${ixSlot} = alloca ${ixLty}`)
            cgOut(`  store ${ixLty} ${needle.v}, ptr ${ixSlot}`)
            text isText = '0'
            if ixObj.ety == 'text' { isText = '1' }
            text ixOut = cgTmp()
            cgOut(`  ${ixOut} = call i64 @festina_array_index_of(ptr ${ixObj.v}, i64 ${ixSize}, ptr ${ixSlot}, i8 ${isText})`)
            // A needle COERCED from a text into a handle is a fresh
            // reference the search only borrows, so it is given back
            // here; the text free below covers a genuine text needle
            // and no-ops on a handle, which is why both are needed.
            if cgIsRefcounted(needle.fty) && needle.fresh {
                cgOut(`  call void ${cgReleaseFnFor(needle.fty, cgRelKeyVal(needle))}(ptr ${needle.v})`)
            }
            cgFreeTextTemp(args[0], needle)
            return cgVal(ixOut, 'i64', 'int')
        }
        if ixObj.fty == 'text' && TEXT_M_FN[m] != null {
            return cgTextMethodCall(m, recv, ixObj, args)
        }
        cgUnported(`.indexOf() on ${ixObj.fty}`)
        return none
    }
    if m == 'push' || m == 'unshift' || m == 'pop' || m == 'shift' {
        Val obj = cgExpr(recv)
        if CG_STUCK { return none }
        if obj.fty != 'arr' {
            cgUnported(`.${m}() on ${obj.fty}`)
            return none
        }
        if cgStorableRefcounted('arr', obj.ety) == false {
            cgUnported(`.${m}() on an array of ${obj.ety}`)
            return none
        }
        text elemLty = cgElemLty(obj.ety)
        text elemSize = '8'
        if obj.ety == 'bool' { elemSize = '1' }
        if m == 'push' || m == 'unshift' {
            Val v = cgExprExpecting(args[0], obj.ety, '')
            if CG_STUCK { return none }
            if cgValIsElem(v, obj.ety) == false {
                cgUnported(`.${m}() of ${v.fty} onto an array of ${obj.ety}`)
                return none
            }
            text stored = v.v
            // The same rule `xs[i] = v` follows: a text element is
            // COPIED unless its source already owns a buffer, and a
            // refcounted one takes its own reference unless the source
            // already holds a fresh +1 nothing else references.
            if SF_NAMES[obj.ety] != null {
                if cgIsOwningRefcountedSource(args[0]) == false {
                    cgOut(`  call void @festina_retain(ptr ${stored})`)
                }
            } else if obj.ety == 'text' && cgOwnsText(args[0], v) == false {
                text o = cgTmp()
                cgOut(`  ${o} = call ptr @festina_text_own(ptr ${stored})`)
                stored = o
            }
            text slot = cgTmp()
            cgOut(`  ${slot} = alloca ${elemLty}`)
            cgOut(`  store ${elemLty} ${stored}, ptr ${slot}`)
            text fn = 'festina_array_push'
            if m == 'unshift' { fn = 'festina_array_unshift' }
            cgOut(`  call void @${fn}(ptr ${obj.v}, ptr ${cgArrayCapacityArg(obj)}, i64 ${elemSize}, ptr ${slot})`)
            // JS hands back the new length, and reading it costs one
            // load -- emitted whether or not anything wants it.
            text lenP = cgTmp()
            cgOut(`  ${lenP} = getelementptr %struct._FestinaArray, ptr ${obj.v}, i32 0, i32 0`)
            text out = cgTmp()
            cgOut(`  ${out} = load i64, ptr ${lenP}`)
            return cgVal(out, 'i64', 'int')
        }
        text slot = cgTmp()
        cgOut(`  ${slot} = alloca ${elemLty}`)
        // Pre-seeded with this element type's own NULL rather than its
        // zero value: for an int, zero is a perfectly ordinary element,
        // and the runtime leaves the slot alone when there is nothing
        // to remove -- so an empty pop() would be indistinguishable
        // from popping a real 0.
        cgOut(`  store ${elemLty} ${cgNullValue(obj.ety)}, ptr ${slot}`)
        text fn = 'festina_array_pop'
        if m == 'shift' { fn = 'festina_array_shift' }
        cgOut(`  call i8 @${fn}(ptr ${obj.v}, ptr ${cgArrayCapacityArg(obj)}, i64 ${elemSize}, ptr ${slot})`)
        text out = cgTmp()
        cgOut(`  ${out} = load ${elemLty}, ptr ${slot}`)
        if obj.ety == 'text' { return cgVal(out, 'ptr', 'text') }
        return cgVal(out, elemLty, obj.ety)
    }

    // claude.md #109/#272: a blob's byte-level readers. The receiver
    // is a handle that already holds the path, so these are single
    // runtime calls with no path to thread through.
    //
    // **`.slice()` emits its receiver TWICE**, and that is the
    // original's output rather than a slip here. `slice` is first
    // claimed by the `ascii` branch, which emits the receiver, finds it
    // is not an ascii, releases it if it owned one, and falls THROUGH
    // -- so the blob branch below emits it again from scratch. The
    // first value is simply unused. Reproducing it matters more than
    // tidying it: this port's job is to agree.
    // claude.md #109: a blob's path-shaped methods, all of one shape --
    // the receiver is a handle that already holds the path, so none of
    // them threads one through. `toText` belongs to this family too
    // but is not here: the conversion family claims the NAME first,
    // emits the receiver, finds a blob matches none of its cases and
    // falls through -- so a blob's toText emits its receiver twice,
    // exactly as `.slice()` does. Reproduced rather than tidied.
    if m == 'write' || m == 'append' || m == 'exists' || m == 'delete' {
        Val r = cgExpr(recv)
        if CG_STUCK { return none }
        if r.fty != 'blob' {
            cgUnported(`.${m}() on ${r.fty}`)
            return none
        }
        text fn = 'festina_blob_exists'
        text retIr = 'i8'
        text retF = 'bool'
        if m == 'write' { fn = 'festina_blob_write' }
        else if m == 'append' { fn = 'festina_blob_append' }
        else if m == 'delete' { fn = 'festina_blob_delete' }
        text out = cgTmp()
        if args.length > 0 {
            Val a = cgExpr(args[0])
            if CG_STUCK { return none }
            cgOut(`  ${out} = call ${retIr} @${fn}(ptr ${r.v}, ptr ${a.v})`)
            cgFreeTextTemp(args[0], a)
        } else {
            cgOut(`  ${out} = call ${retIr} @${fn}(ptr ${r.v})`)
        }
        // toText hands back an owned copy and the rest return scalars,
        // so nothing here points into the handle.
        cgReleaseOwnedReceiver(recv, r)
        if retF == 'text' { return cgVal(out, 'ptr', 'text') }
        return cgVal(out, 'i8', 'bool')
    }

    if m == 'byteAt' || m == 'slice' {
        if m == 'slice' {
            Val first = cgExpr(recv)
            if CG_STUCK { return none }
            // claude.md #256: clamped at both ends by the runtime, so
            // nothing here checks. Answered before the blob path below
            // rather than falling through it, because an ascii
            // receiver has already been emitted by this point.
            // claude.md #328: a TEXT receiver, answered here because
            // the receiver has already been emitted by this point and
            // re-emitting it below would evaluate it twice.
            if first.fty == 'text' {
                return cgTextMethodCall(m, recv, first, args)
            }
            if first.fty == 'ascii' {
                Val sa = cgExprExpecting(args[0], 'int', '')
                if CG_STUCK { return none }
                Val sb = cgExprExpecting(args[1], 'int', '')
                if CG_STUCK { return none }
                text sout = cgTmp()
                cgOut(`  ${sout} = call ptr @festina_ascii_slice(ptr ${first.v}, i64 ${sa.v}, i64 ${sb.v})`)
                cgReleaseOwnedReceiver(recv, first)
                Val sres = cgVal(sout, 'ptr', 'ascii')
                sres.fresh = true
                return sres
            }
            cgReleaseOwnedReceiver(recv, first)
            cgFreeTextTemp(recv, first)
        }
        Val r = cgExpr(recv)
        if CG_STUCK { return none }
        if r.fty != 'blob' {
            cgUnported(`.${m}() on ${r.fty}`)
            return none
        }
        arr[text] avs = []
        int ai = 0
        while ai < args.length {
            Val a = cgExpr(args[ai])
            if CG_STUCK { return none }
            avs.push(a.v)
            ai++
        }
        text out = cgTmp()
        text rty = 'text'
        if m == 'byteAt' {
            cgOut(`  ${out} = call i64 @festina_blob_byte_at(ptr ${r.v}, i64 ${avs[0]})`)
            rty = 'int'
        } else {
            cgOut(`  ${out} = call ptr @festina_blob_slice(ptr ${r.v}, i64 ${avs[0]}, i64 ${avs[1]})`)
        }
        // byteAt answers a scalar and slice an owned copy -- neither
        // points into the handle, so the receiver is released exactly
        // as toText()'s is.
        cgReleaseOwnedReceiver(recv, r)
        if rty == 'int' { return cgVal(out, 'i64', 'int') }
        return cgVal(out, 'ptr', 'text')
    }

    // text.split(sep) -> arr[text], and its inverse arr.join(sep).
    // Both free the SEPARATOR when the expression allocated it, and
    // split frees its receiver too -- an array receiver is a binding
    // rather than a temporary, so join has nothing to free there.
    if m == 'split' && args.length == 1 {
        Val r = cgExpr(recv)
        if CG_STUCK { return none }
        if r.fty != 'text' {
            cgUnported(`.split() on ${r.fty}`)
            return none
        }
        Val sep = cgExpr(args[0])
        if CG_STUCK { return none }
        if sep.fty != 'text' && sep.fty != 'regex' {
            cgUnported(`.split() by ${sep.fty}`)
            return none
        }
        text out = cgTmp()
        // A regex separator is a different call with its arguments the
        // other way round -- the pattern first, the subject second --
        // and a different temporary to reclaim.
        if sep.fty == 'regex' {
            cgOut(`  ${out} = call ptr @festina_regex_split(ptr ${sep.v}, ptr ${r.v})`)
        } else {
            cgOut(`  ${out} = call ptr @festina_text_split(ptr ${r.v}, ptr ${sep.v})`)
        }
        cgFreeTextTemp(recv, r)
        cgFreeTextTemp(args[0], sep)
        cgFreeRegexTemp(args[0], sep)
        return cgArrVal(out, 'text')
    }
    if m == 'join' && args.length == 1 {
        Val r = cgExpr(recv)
        if CG_STUCK { return none }
        if r.fty != 'arr' {
            cgUnported(`.join() on ${r.fty}`)
            return none
        }
        if r.ety == '' {
            cgUnported('.join() on an array of a non-scalar type')
            return none
        }
        Val sep = cgExpr(args[0])
        if CG_STUCK { return none }
        text out = cgTmp()
        // claude.md #116: one runtime function, with the element KIND
        // riding along as a constant -- only the compiler knows an
        // arr[T]'s T, the same reason the JSON renderers are generated
        // per type.
        cgOut(`  ${out} = call ptr @festina_arr_join(ptr ${r.v}, ptr ${sep.v}, ptr ${cgStringConst(r.ety)})`)
        cgFreeTextTemp(args[0], sep)
        return cgVal(out, 'ptr', 'text')
    }

    // claude.md #159/#233: `text.toStruct(T)` / `text.toArr(T)`. The
    // whole call site is bracketed by cleanup-stack registrations,
    // because a parse can still throw at any point: a temporary
    // receiver text, the cursor, and -- once the builder has returned
    // it -- the finished value itself, which festina_json_expect_end
    // can still reject for trailing data. That last one is the one
    // that is easy to miss: by then the value is off the builder's own
    // frame and nothing else owns it yet.
    if m == 'toStruct' || m == 'toArr' {
        if args.length != 1 || args[0].kind != 'TypeArg' {
            cgUnported(`.${m}() without a type argument`)
            return none
        }
        Val rv = cgExpr(recv)
        if CG_STUCK { return none }
        if rv.fty != 'text' {
            cgUnported(`.${m}() on ${rv.fty}`)
            return none
        }
        Ty tt = resolveTypeField(args[0], 'type_expr')
        text tfty = cgFtyOfTy(tt)
        text tkey = cgTyKeyOf(tt)
        if tfty == '' || tfty == 'void' {
            cgUnported(`.${m}() into an unsupported type`)
            return none
        }
        bool owningRecv = cgOwnsText(recv, rv)
        if owningRecv {
            cgOut(`  call void @festina_cleanup_push(ptr ${rv.v}, ptr @free)`)
        }
        text cursor = cgTmp()
        cgOut(`  ${cursor} = call ptr @festina_json_cursor_new(ptr ${rv.v})`)
        cgOut(`  call void @festina_cleanup_push(ptr ${cursor}, ptr @festina_json_cursor_free)`)
        text builder = ''
        text resFty = ''
        text resKey = ''
        if m == 'toStruct' {
            if tfty != 'struct' {
                cgUnported(`.toStruct() into a ${tfty}`)
                return none
            }
            builder = cgFromJsonStructFn(tkey)
            resFty = 'struct'
            resKey = tkey
        } else {
            text ety = tfty
            if tfty == 'struct' { ety = tkey }
            else if tfty == 'arr' || tfty == 'map' { ety = cgTypeKey(tfty, tkey) }
            builder = cgFromJsonArrFn(ety)
            resFty = 'arr'
            resKey = ety
        }
        text jout = cgTmp()
        cgOut(`  ${jout} = call ptr ${builder}(ptr ${cursor})`)
        cgOut(`  call void @festina_cleanup_push(ptr ${jout}, ptr ${cgReleaseFnFor(resFty, resKey)})`)
        cgOut(`  call void @festina_json_expect_end(ptr ${cursor})`)
        cgOut('  call void @festina_cleanup_pop()')
        cgOut('  call void @festina_cleanup_pop()')
        if owningRecv { cgOut('  call void @festina_cleanup_pop()') }
        cgOut(`  call void @festina_json_cursor_free(ptr ${cursor})`)
        cgFreeTextTemp(recv, rv)
        if resFty == 'struct' { return cgStructVal(jout, resKey) }
        return cgArrVal(jout, resKey)
    }

    // claude.md #67/#68/#107: the regex trio. `pattern.test(value)`,
    // `value.match(pattern)` and `value.replace(search, replacement)`
    // -- note that test's receiver is the PATTERN and match's is the
    // text, which is the original's asymmetry rather than a slip.
    //
    // How many matches a replace touches is not decided here: a regex
    // carries its own `g` flag and the runtime reads it, while a text
    // search has no flags and replaces the first match only. There is
    // nothing left for codegen to pass, which is the point -- the old
    // constant argument could never have said "global" for a pattern
    // built at runtime.
    if m == 'test' && args.length == 1 {
        Val rx = cgExpr(recv)
        if CG_STUCK { return none }
        if rx.fty == 'regex' {
            Val sv = cgExpr(args[0])
            if CG_STUCK { return none }
            text tout = cgTmp()
            cgOut(`  ${tout} = call i8 @festina_regex_test(ptr ${rx.v}, ptr ${sv.v})`)
            cgFreeTextTemp(args[0], sv)
            cgFreeRegexTemp(recv, rx)
            return cgVal(tout, 'i8', 'bool')
        }
        cgUnported(`.test() on ${rx.fty}`)
        return none
    }
    if m == 'match' && args.length == 1 {
        Val sv = cgExpr(recv)
        if CG_STUCK { return none }
        if sv.fty == 'text' {
            Val rx = cgExpr(args[0])
            if CG_STUCK { return none }
            text mout = cgTmp()
            cgOut(`  ${mout} = call ptr @festina_regex_match(ptr ${rx.v}, ptr ${sv.v})`)
            cgFreeTextTemp(recv, sv)
            cgFreeRegexTemp(args[0], rx)
            return cgVal(mout, 'ptr', 'text')
        }
        cgUnported(`.match() on ${sv.fty}`)
        return none
    }
    if m == 'replace' && args.length == 2 {
        Val sv = cgExpr(recv)
        if CG_STUCK { return none }
        if sv.fty == 'text' {
            Val needle = cgExpr(args[0])
            if CG_STUCK { return none }
            Val repl = cgExpr(args[1])
            if CG_STUCK { return none }
            text rout2 = cgTmp()
            if needle.fty == 'regex' {
                cgOut(`  ${rout2} = call ptr @festina_regex_replace(ptr ${needle.v}, ptr ${sv.v}, ptr ${repl.v})`)
            } else {
                cgOut(`  ${rout2} = call ptr @festina_str_replace(ptr ${sv.v}, ptr ${needle.v}, ptr ${repl.v})`)
            }
            cgFreeTextTemp(recv, sv)
            cgFreeTextTemp(args[0], needle)
            cgFreeRegexTemp(args[0], needle)
            cgFreeTextTemp(args[1], repl)
            return cgVal(rout2, 'ptr', 'text')
        }
        cgUnported(`.replace() on ${sv.fty}`)
        return none
    }

    // claude.md #109: `.save()` and `.saveCopy()` on a handle. The
    // receiver already holds its own path, so the no-argument form
    // passes a NULL path and the runtime uses it -- which is why these
    // take a `ptr` either way rather than having two shapes.
    if m == 'save' || m == 'saveCopy' {
        Val h = cgExpr(recv)
        if CG_STUCK { return none }
        text base = ''
        if h.fty == 'blob' { base = 'festina_blob' }
        // An img and an aud take the identical pair, against their own
        // runtime. Only the feature flag differs: saving an image links
        // the graphics object, saving a clip links the audio one.
        if h.fty == 'img' {
            base = 'festina_image'
            CG_USES_GRAPHICS_CODE = true
        }
        if h.fty == 'aud' {
            base = 'festina_audio'
            CG_USES_AUDIO = true
        }
        if base == '' {
            cgUnported(`.${m}() on ${h.fty}`)
            return none
        }
        text suffix = '_save'
        if m == 'saveCopy' { suffix = '_save_copy' }
        text pathV = 'null'
        Val pathArg
        if args.length > 0 {
            pathArg = cgExpr(args[0])
            if CG_STUCK { return none }
            pathV = pathArg.v
        }
        text sout = cgTmp()
        cgOut(`  ${sout} = call i8 @${base}${suffix}(ptr ${h.v}, ptr ${pathV})`)
        if args.length > 0 { cgFreeTextTemp(args[0], pathArg) }
        cgReleaseOwnedReceiver(recv, h)
        return cgVal(sout, 'i8', 'bool')
    }

    // claude.md #184: `.sort(cmp)` -- an in-place, stable sort whose
    // comparator is a first-class function value. Nothing here is
    // retained, copied or released: a function value is already a bare
    // pointer (claude.md #141) rather than a heap value, and the sort
    // itself only repositions each element's raw slot within the same
    // buffer. The runtime's comparator ABI takes two `void*` slots and
    // an opaque userdata, so a generated trampoline decodes the slots
    // into this element type and calls through -- and `userdata` IS
    // the callback pointer, not a payload to read one out of, because
    // festina_array_sort hands back unchanged whatever it was given.
    if m == 'sort' {
        if args.length != 1 {
            cgUnported('.sort() with other than one argument')
            return none
        }
        Val sobj = cgExpr(recv)
        if CG_STUCK { return none }
        if sobj.fty != 'arr' {
            cgUnported(`.sort() on ${sobj.fty}`)
            return none
        }
        if cgStorableRefcounted('arr', sobj.ety) == false {
            cgUnported(`.sort() on an array of ${sobj.ety}`)
            return none
        }
        Val cmp = cgExpr(args[0])
        if CG_STUCK { return none }
        if cmp.fty != 'func' {
            cgUnported(`.sort() with a comparator of type ${cmp.fty}`)
            return none
        }
        text tramp = cgSortTrampoline(sobj.ety)
        text ssize = '8'
        if sobj.ety == 'bool' { ssize = '1' }
        cgOut(`  call void @festina_array_sort(ptr ${sobj.v}, i64 ${ssize}, ptr ${tramp}, ptr ${cmp.v})`)
        return cgVal('0', 'void', 'void')
    }

    // claude.md #72: `m.forEach(fn)` visits every live entry as
    // (value, key). The runtime walks buckets it understands and knows
    // nothing about T, so a generated trampoline reinterprets the raw
    // i64 into this map's value type and calls the callback. Semantic
    // analysis has already established the argument is a declared
    // function of the right shape, so its own symbol is the callback.
    if m == 'forEach' {
        if args.length != 1 {
            cgUnported('.forEach() with other than one argument')
            return none
        }
        Val fobj = cgExpr(recv)
        if CG_STUCK { return none }
        if fobj.fty != 'map' {
            cgUnported(`.forEach() on ${fobj.fty}`)
            return none
        }
        if fobj.ety == '' || cgElemLty(fobj.ety) == '' {
            cgUnported('.forEach() on a map of a non-scalar type')
            return none
        }
        if args[0].kind != 'Identifier' {
            cgUnported('.forEach() with a non-identifier callback')
            return none
        }
        text cbName = `@${rawText(args[0], 'name')}`
        text ftramp = cgMapForEachTrampoline(fobj.ety, cbName)
        text fEntP = cgTmp()
        cgOut(`  ${fEntP} = getelementptr %struct._FestinaMap, ptr ${fobj.v}, i32 0, i32 1`)
        text fEnt = cgTmp()
        cgOut(`  ${fEnt} = load ptr, ptr ${fEntP}`)
        text fCapP = cgTmp()
        cgOut(`  ${fCapP} = getelementptr %struct._FestinaMap, ptr ${fobj.v}, i32 0, i32 2`)
        text fCap = cgTmp()
        cgOut(`  ${fCap} = load i64, ptr ${fCapP}`)
        cgOut(`  call void @festina_map_for_each(ptr ${fEnt}, i64 ${fCap}, ptr ${ftramp})`)
        return cgVal('0', 'void', 'void')
    }

    // claude.md #186: `m.keys()` answers an arr[text] and `m.values()`
    // an arr[T], both built by the runtime into a header this call
    // allocates. The receiver is NOT released, matching forEach's own
    // precedent: every call site is a plain named map, never a chained
    // call-result temporary.
    //
    // keys needs nothing but the entries and the capacity, because a
    // key is always text. values needs the element type spelled out as
    // three constants -- stride, "is refcounted", "is text" -- since
    // the runtime walks a map's buckets without knowing what is in
    // them, and only the compiler does.
    if m == 'keys' || m == 'values' {
        if args.length != 0 {
            cgUnported(`.${m}() with arguments`)
            return none
        }
        Val mv = cgExpr(recv)
        if CG_STUCK { return none }
        if mv.fty != 'map' {
            cgUnported(`.${m}() on ${mv.fty}`)
            return none
        }
        if mv.ety == '' || cgElemLty(mv.ety) == '' {
            cgUnported(`.${m}() on a map of a non-scalar type`)
            return none
        }
        text kEntP = cgTmp()
        cgOut(`  ${kEntP} = getelementptr %struct._FestinaMap, ptr ${mv.v}, i32 0, i32 1`)
        text kEnt = cgTmp()
        cgOut(`  ${kEnt} = load ptr, ptr ${kEntP}`)
        text kCapP = cgTmp()
        cgOut(`  ${kCapP} = getelementptr %struct._FestinaMap, ptr ${mv.v}, i32 0, i32 2`)
        text kCap = cgTmp()
        cgOut(`  ${kCap} = load i64, ptr ${kCapP}`)
        text dst = cgFreshHeader('%struct._FestinaArray')
        if m == 'keys' {
            cgOut(`  call void @festina_map_keys(ptr ${kEnt}, i64 ${kCap}, ptr ${dst})`)
            return cgArrVal(dst, 'text')
        }
        text vSize = '8'
        if mv.ety == 'bool' { vSize = '1' }
        text vRef = '0'
        if SF_NAMES[mv.ety] != null { vRef = '1' }
        text vText = '0'
        if mv.ety == 'text' { vText = '1' }
        cgOut(`  call void @festina_map_values(ptr ${kEnt}, i64 ${kCap}, i64 ${vSize}, i8 ${vRef}, i8 ${vText}, ptr ${dst})`)
        return cgArrVal(dst, mv.ety)
    }

    // Everything this slice does not implement is refused BEFORE the
    // receiver is emitted, so a refusal never leaves half an
    // expression behind for the next statement to trip over.
    bool known = false
    if m == 'toFloat' && args.length == 0 { known = true }
    if m == 'toInt' && args.length == 0 { known = true }
    if m == 'trim' && args.length == 0 { known = true }
    if m == 'toChar' && args.length == 0 { known = true }
    if m == 'toText' && args.length == 0 { known = true }
    if m == 'charCodeAt' && args.length == 1 { known = true }
    if m == 'toAscii' && args.length == 0 { known = true }
    // claude.md #328: the text methods with no other receiver type to
    // compete with. `slice`, `indexOf` and `toFloat` are not here --
    // each already has a branch above for another receiver, and each
    // hands a TEXT receiver to the same helper from inside it.
    if m == 'startsWith' && args.length == 1 { known = true }
    if m == 'endsWith' && args.length == 1 { known = true }
    if m == 'toLowerCase' && args.length == 0 { known = true }
    if m == 'toUpperCase' && args.length == 0 { known = true }
    if m == 'repeat' && args.length == 1 { known = true }
    // `indexOf` has no other receiver implemented here yet, so unlike
    // slice/toFloat it is gated rather than reached from a branch above.
    if m == 'indexOf' && args.length >= 1 && args.length <= 2 { known = true }
    if known == false {
        // claude.md #141: a call through a stored FUNCTION VALUE
        // reached by member access -- a struct field, an array element,
        // a map value. Checked LAST, after every recognized method name
        // above, so an established one is never shadowed by it; and the
        // callee is read through the ORDINARY expression path, because
        // reading `h.cb` in order to call it is the same read as
        // binding it.
        Val cvv = cgExpr(callee)
        if CG_STUCK { return none }
        if cvv.fty == 'func' { return cgCallFuncValue(e, cvv) }
        cgUnported(`method .${m}()`)
        return none
    }

    Val r = cgExpr(recv)
    if CG_STUCK { return none }

    if r.fty == 'text' && TEXT_M_FN[m] != null {
        return cgTextMethodCall(m, recv, r, args)
    }

    if m == 'toFloat' {
        if r.fty != 'int' {
            cgUnported(`.toFloat() on ${r.fty}`)
            return none
        }
        text out = cgTmp()
        cgOut(`  ${out} = sitofp i64 ${r.v} to double`)
        return cgVal(out, 'double', 'float')
    }
    if m == 'toInt' {
        // An ascii payload is a plain NUL-terminated byte buffer, so
        // the SAME runtime call serves both receivers; only the
        // release differs, ascii being refcounted where text is freed
        // outright. The analyzer always accepted this receiver and this
        // stage had no branch for it, which made `a.toText().toInt()`
        // the workaround -- an allocation and a UTF-8 walk to reach a
        // parse that could already read these bytes.
        if r.fty == 'ascii' {
            text aout = cgTmp()
            cgOut(`  ${aout} = call i64 @festina_text_to_int(ptr ${r.v})`)
            cgReleaseOwnedReceiver(recv, r)
            return cgVal(aout, 'i64', 'int')
        }
        if r.fty != 'text' {
            cgUnported(`.toInt() on ${r.fty}`)
            return none
        }
        text out = cgTmp()
        cgOut(`  ${out} = call i64 @festina_text_to_int(ptr ${r.v})`)
        cgFreeTextTemp(recv, r)
        return cgVal(out, 'i64', 'int')
    }
    if m == 'trim' {
        if r.fty != 'text' {
            cgUnported(`.trim() on ${r.fty}`)
            return none
        }
        text out = cgTmp()
        cgOut(`  ${out} = call ptr @festina_text_trim(ptr ${r.v})`)
        cgFreeTextTemp(recv, r)
        return cgVal(out, 'ptr', 'text')
    }
    if m == 'toAscii' {
        if r.fty != 'text' {
            cgUnported(`.toAscii() on ${r.fty}`)
            return none
        }
        // claude.md #256: validating, and null for anything not
        // representable one byte per character. Unlike the COERCION of
        // a literal, this is always a real call -- the receiver is an
        // arbitrary expression whose bytes are not known here.
        text aout = cgTmp()
        cgOut(`  ${aout} = call ptr @festina_ascii_from_text(ptr ${r.v})`)
        cgFreeTextTemp(recv, r)
        Val ares = cgVal(aout, 'ptr', 'ascii')
        ares.fresh = true
        return ares
    }
    if m == 'charCodeAt' {
        // claude.md #258: on an ASCII this is emitted INLINE, with no
        // call at all. One byte per character means the byte at offset
        // i IS the code point, so the whole operation is a bounds check
        // and a load -- and a scan loop is the only place it is ever
        // hot, which is exactly where a call per character showed up in
        // the char_scan benchmark.
        if r.fty == 'ascii' {
            Val aidx = cgExpr(args[0])
            if CG_STUCK { return none }
            text acode = cgAsciiCharCodeAt(r.v, aidx.v)
            cgReleaseOwnedReceiver(recv, r)
            return cgVal(acode, 'i64', 'int')
        }
        if r.fty != 'text' {
            cgUnported(`.charCodeAt() on ${r.fty}`)
            return none
        }
        Val idx = cgExpr(args[0])
        if CG_STUCK { return none }
        text out = cgTmp()
        cgOut(`  ${out} = call i64 @festina_text_char_code_at(ptr ${r.v}, i64 ${idx.v})`)
        cgFreeTextTemp(recv, r)
        return cgVal(out, 'i64', 'int')
    }
    if m == 'toChar' {
        if r.fty != 'int' {
            cgUnported(`.toChar() on ${r.fty}`)
            return none
        }
        text out = cgTmp()
        cgOut(`  ${out} = call ptr @festina_int_to_char(i64 ${r.v})`)
        return cgVal(out, 'ptr', 'text')
    }
    // .toText() is the explicit spelling of exactly what a template
    // interpolation already does, so it shares cgToText rather than
    // having a copy that could drift from it.
    // The fall-through the original takes, receiver and all. `toText`
    // is a method name three separate blocks in the original claim --
    // scalars and containers, then blob's file methods, then http's --
    // and each emits the receiver BEFORE looking at its type. So a blob
    // receiver is emitted twice and an http one three times, and which
    // emission the call itself uses is observable in the numbering.
    if r.fty == 'blob' || r.fty == 'http' {
        Val again = cgExpr(recv)
        if CG_STUCK { return none }
        if r.fty == 'blob' {
            text bt = cgTmp()
            cgOut(`  ${bt} = call ptr @festina_blob_to_text(ptr ${again.v})`)
            cgReleaseOwnedReceiver(recv, again)
            return cgVal(bt, 'ptr', 'text')
        }
        // claude.md #151: a response's own body, decoded as text. Not a
        // rendering of the handle at all -- it is the one method on
        // this receiver that reaches into the connection.
        Val hagain = cgExpr(recv)
        if CG_STUCK { return none }
        return cgHttpMethod('toText', recv, hagain, args)
    }
    // A struct, a row or a container renders as JSON, through the same
    // cgToText a template interpolation uses -- one path rather than
    // two that could drift apart.
    if r.fty == 'struct' || r.fty == 'table' || r.fty == 'arr' || r.fty == 'map' {
        Val t = cgToText(r)
        if CG_STUCK { return none }
        cgReleaseOwnedReceiver(recv, r)
        return t
    }
    // claude.md #256: the characters, through that same path -- which
    // is what keeps `${a}`, `log(a)` and `a.toText()` from ever
    // disagreeing about what an ascii looks like.
    if r.fty == 'ascii' {
        Val at = cgToText(r)
        if CG_STUCK { return none }
        cgReleaseOwnedReceiver(recv, r)
        return at
    }
    if r.fty != 'int' && r.fty != 'float' && r.fty != 'bool' {
        cgUnported(`.toText() on ${r.fty}`)
        return none
    }
    return cgToText(r)
}

// claude.md #108: a call BORROWS every argument for its duration, so
// an argument the expression itself allocated is the caller's to
// reclaim once the call returns. An owning refcounted argument is
// released and an owning text one is freed -- sound because a callee
// that KEPT anything took its own reference on the way to wherever it
// stored it (an escaping parameter retains at binding, a global or
// field store retains, a returned alias is retained by the return
// path), so the caller's is provably the last one nothing else will
// drop.
// claude.md #236: the call-site half of throw unwinding. A call site
// owns whatever fresh argument values it built -- a literal, a
// template text, a call result, a handle a coercion minted -- and
// releases them right after the call returns. A callee that THROWS
// never returns here, so those temporaries were the one thing left
// leaking once every frame's locals were covered. Registered as
// (value, release) pairs for the duration of the call only; no slot is
// needed, which is the same shape the JSON builders use.
//
// The predicate is deliberately the same one cgFreeCallArgs uses:
// exactly what that function would free is exactly what a throw has to
// free instead, and two predicates that could drift apart would leak
// on one path or double-free on the other.
int func cgGuardCallArgs(args:arr[Node], vals:arr[Val]) {
    if CG_HAS_TRY == false { return 0 }
    int pushed = 0
    int i = 0
    while i < vals.length {
        Val a = vals[i]
        if cgIsRefcounted(a.fty) {
            if cgOwnsRefcounted(args[i], a) {
                cgOut(`  call void @festina_cleanup_push(ptr ${a.v}, ptr ${cgReleaseFnFor(a.fty, cgRelKeyVal(a))})`)
                pushed++
            }
        } else if a.fty == 'text' {
            if cgOwnsText(args[i], a) {
                cgOut(`  call void @festina_cleanup_push(ptr ${a.v}, ptr @free)`)
                pushed++
            }
        }
        i++
    }
    return pushed
}

void func cgUnguardCallArgs(pushed:int) {
    if pushed > 0 { cgOut(`  call void @festina_cleanup_pop_n(i64 ${pushed})`) }
}

void func cgFreeCallArgs(args:arr[Node], vals:arr[Val]) {
    int i = 0
    while i < vals.length {
        Val a = vals[i]
        if cgIsRefcounted(a.fty) {
            if cgIsOwningRefcountedSource(args[i]) || a.fresh {
                cgOut(`  call void ${cgReleaseFnFor(a.fty, cgRelKeyVal(a))}(ptr ${a.v})`)
            }
        } else {
            cgFreeTextTemp(args[i], a)
        }
        i++
    }
}

// claude.md #141: calling through a function value already in hand,
// which is what a member-access callee gives -- a struct field, an
// array element, a map value.
//
// Deliberately NOT sharing cgIndirectCall's body: this form emits no
// cleanup-stack guard around the call at all, which is the original's
// shape and is visible in the IR.
Val func cgCallFuncValue(e:Node, fnv:Val) {
    Val none
    text sig = fnv.ety
    if sig == '' {
        cgUnported('call through a computed member')
        return none
    }
    arr[text] ptys = cgSigParams(sig)
    arr[Node] args = listOf(e, 'args')
    if args.length != ptys.length {
        cgUnported(`call through a member with ${args.length} arguments`)
        return none
    }
    arr[text] parts = []
    arr[Val] argVals = []
    int i = 0
    while i < args.length {
        text pf = cgSigFty(ptys[i])
        Val a = cgExprExpecting(args[i], pf, cgSigKey(ptys[i]))
        if CG_STUCK { return none }
        parts.push(`${cgLtyOf(pf)} ${a.v}`)
        argVals.push(a)
        i++
    }
    text joined = ''
    int j = 0
    while j < parts.length {
        if j > 0 { joined = joined + ', ' }
        joined = joined + parts[j]
        j++
    }
    text rf = cgSigFty(cgSigRet(sig))
    if rf == 'void' {
        cgOut(`  call void ${fnv.v}(${joined})`)
        cgFreeCallArgs(args, argVals)
        return cgVal('', 'void', 'void')
    }
    text out = cgTmp()
    cgOut(`  ${out} = call ${cgLtyOf(rf)} ${fnv.v}(${joined})`)
    cgFreeCallArgs(args, argVals)
    text rkey = cgSigKey(cgSigRet(sig))
    if rf == 'struct' { return cgStructVal(out, rkey) }
    if rf == 'arr' { return cgArrVal(out, rkey) }
    if rf == 'map' { return cgMapVal(out, rkey) }
    return cgVal(out, cgLtyOf(rf), rf)
}

// claude.md #141: calling through a function VALUE held by a BINDING.
// The pointer is loaded from the slot, every argument is emitted
// against the signature's own parameter type, and the call spells each
// argument's LLVM type explicitly -- an indirect callee carries none of
// that itself.
Val func cgIndirectCall(e:Node, name:text) {
    Val none
    text sig = cgEtyOf(name)
    if sig == '' {
        cgUnported(`call through ${name}`)
        return none
    }
    arr[text] ptys = cgSigParams(sig)
    arr[Node] args = listOf(e, 'args')
    if args.length != ptys.length {
        cgUnported(`call through ${name} with ${args.length} arguments`)
        return none
    }
    text fnPtr = cgTmp()
    cgOut(`  ${fnPtr} = load ptr, ptr ${cgSlotOf(name)}`)
    arr[text] parts = []
    arr[Val] argVals = []
    int i = 0
    while i < args.length {
        text pf = cgSigFty(ptys[i])
        Val a = cgExprExpecting(args[i], pf, cgSigKey(ptys[i]))
        if CG_STUCK { return none }
        parts.push(`${cgLtyOf(pf)} ${a.v}`)
        argVals.push(a)
        i++
    }
    text joined = ''
    int j = 0
    while j < parts.length {
        if j > 0 { joined = joined + ', ' }
        joined = joined + parts[j]
        j++
    }
    text rf = cgSigFty(cgSigRet(sig))
    int guarded = cgGuardCallArgs(args, argVals)
    if rf == 'void' {
        cgOut(`  call void ${fnPtr}(${joined})`)
        cgUnguardCallArgs(guarded)
        cgFreeCallArgs(args, argVals)
        return cgVal('', 'void', 'void')
    }
    text out = cgTmp()
    cgOut(`  ${out} = call ${cgLtyOf(rf)} ${fnPtr}(${joined})`)
    cgUnguardCallArgs(guarded)
    cgFreeCallArgs(args, argVals)
    text rkey = cgSigKey(cgSigRet(sig))
    if rf == 'struct' { return cgStructVal(out, rkey) }
    if rf == 'arr' { return cgArrVal(out, rkey) }
    if rf == 'map' { return cgMapVal(out, rkey) }
    return cgVal(out, cgLtyOf(rf), rf)
}

Val func cgCall(e:Node, wantValue:bool) {
    Val none
    Node callee = childOf(e, 'callee')
    if callee != null && callee.kind == 'Member' {
        if fieldOf(callee, 'computed').raw == 'true' {
            // claude.md #141: every method branch below is spelled for
            // a NAMED property, so a computed callee -- `fns[0](x)`,
            // `handlers[key](x)` -- can only be a stored function
            // VALUE. Read it the way any other expression position
            // would and call through it.
            Val ccv = cgExpr(callee)
            if CG_STUCK { return none }
            if ccv.fty == 'func' { return cgCallFuncValue(e, ccv) }
            cgUnported(`call through a computed member on ${ccv.fty}`)
            return none
        }
        Node recv = childOf(callee, 'obj')
        text prop = rawText(callee, 'prop')
        // claude.md #217: both halves of the reply mechanism are
        // checked BEFORE a thread's own name namespace, and that
        // ordering is the original's rather than a preference: an
        // `on message` parameter is conventionally called `worker`,
        // and nothing stops a thread being called that too -- in
        // which case `worker.reply(x)` reaching the namespace branch
        // first would compile as a completely different method.
        if prop == 'reply' {
            cgThreadReply(recv, listOf(e, 'args'))
            if CG_STUCK { return none }
            return cgVal('0', 'void', 'void')
        }
        if prop == 'callback' && recv != null && recv.kind == 'Call' {
            if cgIsPostMessageCallee(childOf(recv, 'callee')) {
                cgPostMessageCallback(e, callee)
                if CG_STUCK { return none }
                return cgVal('0', 'void', 'void')
            }
        }
        // claude.md #195/#209: a declared thread's -- or pool's -- own
        // name is a closed namespace, so this is checked ahead of
        // everything else in this branch. `pool[i]` is peeled off into
        // a receiver and an index expression here, the same way the
        // analyzer peels it.
        if recv != null && recv.kind == 'Identifier' {
            text trn = rawText(recv, 'name')
            if CG_TH_DECL[trn] != null || CG_POOL_N[trn] != null {
                return cgThreadMethod(e, callee, recv, null)
            }
        }
        if recv != null && recv.kind == 'Member' {
            if fieldOf(recv, 'computed').raw == 'true' {
                Node pbase = childOf(recv, 'obj')
                if pbase != null && pbase.kind == 'Identifier' {
                    if CG_POOL_N[rawText(pbase, 'name')] != null {
                        return cgThreadMethod(e, callee, pbase, childOf(recv, 'prop'))
                    }
                }
            }
        }
        if recv != null && recv.kind == 'Identifier' {
            // specification.md 6.7/16.2: `Math` is a NAMESPACE, taken
            // on the receiver's NAME before any scope is consulted --
            // which is exactly why claude.md #339 makes a binding of
            // that name a compile error, so nothing can ever be lost to
            // this branch. The `cgIsMathMethod` test is what it always
            // was and stays: semantic analysis has already rejected any
            // other `prop`, and matching the original's shape here
            // matters more than shortening it.
            if rawText(recv, 'name') == 'Math' && cgIsMathMethod(prop) {
                return cgMathCall(e, prop)
            }
            // claude.md #341: `t.near(a, b, tol)` on a `test` binding
            // (specification.md 11.7.2). Removed exactly like a plain
            // assertion, and for the same reason: this compiler only
            // ever produces an ordinary build.
            if TEST_NAMES[rawText(recv, 'name')] != null {
                if CG_TESTS { return cgAssertionNear(e, rawText(recv, 'name')) }
                return cgVal('1', 'i8', 'bool')
            }
        }
        return cgMethodCall(e, callee)
    }
    if callee == null || callee.kind != 'Identifier' {
        cgUnported('call through a non-identifier callee')
        return none
    }
    text name = rawText(callee, 'name')
    // claude.md #341: an ASSERTION -- a call of a `test` binding
    // (specification.md 11.7.1). An ordinary build removes it from the
    // program entirely, arguments included, so nothing is emitted and
    // the expression answers `true`: nothing failed, because nothing
    // ran. Checked before every builtin below, which is safe because
    // a `test` binding may not take a builtin's name in the first place
    // (6.7) and so can never shadow one.
    if TEST_NAMES[name] != null {
        if CG_TESTS { return cgAssertion(e, name) }
        return cgVal('1', 'i8', 'bool')
    }
    // claude.md #208: the bare, context-implicit send -- FROM the
    // thread whose body is being emitted, TO main. Checked first, and
    // only inside a thread: at the top level `postMessage` is an
    // ordinary name with nothing declared to answer to it.
    if name == 'postMessage' && CG_THREAD_HANDLE != '' {
        cgBarePostMessage(listOf(e, 'args'))
        return cgVal('0', 'void', 'void')
    }
    // claude.md #131: `close(code)` ends the program, running a
    // declared `on exit(code:int)` handler on the way out --
    // festina_program_exit does both, because the registered handler
    // is a runtime concern rather than something codegen calls here.
    // Checked before the user-function table so a program that happens
    // to declare its own `close` still gets the builtin, which is the
    // original's own order.
    // claude.md #116: the timers. setTimeout/setInterval take a
    // declared function's own symbol -- semantic analysis has already
    // established the shape -- and answer an id the clear pair takes
    // back. Only the two SCHEDULING calls make a program "use timers";
    // clearing alone schedules nothing, the same "only pay for what
    // you use" rule loadImage() follows.
    // claude.md #118: `regex(pattern, flags)` -- memoized per call
    // SITE rather than cached. The runtime remembers what this site
    // compiled last time, reuses it on a match and recompiles on a
    // mismatch, so a fixed pattern built from config costs what a
    // literal does and a genuinely varying one is never served a stale
    // automaton. Evicting the superseded compilation is safe only
    // because a regex is refcounted: a binding still aliasing the old
    // one keeps it alive.
    if name == 'regex' {
        arr[Node] rargs = listOf(e, 'args')
        if rargs.length == 0 {
            cgUnported('regex() with no pattern')
            return none
        }
        Val pv = cgExpr(rargs[0])
        if CG_STUCK { return none }
        if pv.fty != 'text' {
            cgUnported(`regex() pattern of type ${pv.fty}`)
            return none
        }
        text flagsV = ''
        Val fv
        if rargs.length > 1 {
            fv = cgExpr(rargs[1])
            if CG_STUCK { return none }
            if fv.fty != 'text' {
                cgUnported(`regex() flags of type ${fv.fty}`)
                return none
            }
            flagsV = fv.v
        } else {
            flagsV = cgStringConst('')
        }
        text memo = `@.regex.memo.${CG_REGEX_MEMOS}`
        CG_REGEX_MEMOS = CG_REGEX_MEMOS + 1
        CG_EXTRA.push(`${memo} = private global [3 x ptr] zeroinitializer`)
        text rout = cgTmp()
        cgOut(`  ${rout} = call ptr @festina_regex_compile_memo(ptr ${pv.v}, ptr ${flagsV}, ptr ${memo})`)
        // claude.md #83: the memo strdups whatever it keeps and
        // regcomp reads its argument inline, so neither pointer is
        // held past this call and a temporary passed for either is the
        // caller's to free.
        cgFreeTextTemp(rargs[0], pv)
        if rargs.length > 1 { cgFreeTextTemp(rargs[1], fv) }
        return cgVal(rout, 'ptr', 'regex')
    }
    // claude.md #93/#132: time, and the two filesystem calls that
    // stayed free functions when the rest moved onto `blob` itself.
    // Each frees any text temporary it was handed: none of these
    // runtime functions keeps a pointer past the call -- the file
    // helpers read or write and close, strftime copies into its own
    // buffer.
    // claude.md #94: a canvas operation is a name, a runtime function
    // and a fixed argument list. Every one of them paints or configures
    // the OFFSCREEN canvas, which needs no window -- see the table's
    // own comment for the three that do and are therefore not in it.
    if CG_CANVAS_OPS[name] != null {
        arr[text] spec = CG_CANVAS_OPS[name].split('|')
        arr[text] argLtys = []
        if spec[1] != '' { argLtys = spec[1].split(',') }
        arr[Node] cargs2 = listOf(e, 'args')
        if cargs2.length != argLtys.length {
            cgUnported(`${name}() with ${cargs2.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        if CG_WINDOW_OPS[name] != null { CG_USES_WINDOW = true }
        text cjoined = ''
        int cq = 0
        while cq < cargs2.length {
            text want = 'int'
            if argLtys[cq] == 'double' { want = 'float' }
            Val cv = cgExprExpecting(cargs2[cq], want, '')
            if CG_STUCK { return none }
            if cv.lty != argLtys[cq] {
                cgUnported(`${name}() argument of type ${cv.fty}`)
                return none
            }
            if cq > 0 { cjoined = cjoined + ', ' }
            cjoined = cjoined + `${argLtys[cq]} ${cv.v}`
            cq++
        }
        cgOut(`  call void @${spec[0]}(${cjoined})`)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #89: the style setters record state and draw nothing,
    // so they open no window either. One argument is an already-packed
    // `color`; three are raw channels, for a colour chosen at runtime.
    if name == 'fillStyle' || name == 'borderColor' {
        arr[Node] sargs = listOf(e, 'args')
        if sargs.length != 1 && sargs.length != 3 {
            cgUnported(`${name}() with ${sargs.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        // claude.md #91: ONE argument is an already-packed `color`,
        // whether it came from a declaration's own literal or from
        // another colour-typed binding. Three are raw channels, for a
        // colour chosen at runtime.
        if sargs.length == 1 {
            text cfn = 'festina_set_fill_color'
            if name == 'borderColor' { cfn = 'festina_set_border_color' }
            Val cv2 = cgExprExpecting(sargs[0], 'color', '')
            if CG_STUCK { return none }
            cgOut(`  call void @${cfn}(i64 ${cv2.v})`)
            return cgVal('0', 'void', 'void')
        }
        text sfn = 'festina_set_fill_rgb'
        if name == 'borderColor' { sfn = 'festina_set_border_rgb' }
        arr[text] schan = []
        int sq = 0
        while sq < 3 {
            Val sv = cgExprExpecting(sargs[sq], 'int', '')
            if CG_STUCK { return none }
            if sv.fty != 'int' {
                cgUnported(`${name}() channel of type ${sv.fty}`)
                return none
            }
            schan.push(sv.v)
            sq++
        }
        cgOut(`  call void @${sfn}(i64 ${schan[0]}, i64 ${schan[1]}, i64 ${schan[2]})`)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #95: drawing paints the OFFSCREEN canvas too. Each of
    // these has more than one form, picked purely by argument count --
    // a trailing `color` overrides the current fillStyle for this call
    // alone -- and semantic analysis has already confirmed exactly one
    // form matches, so the count is a safe discriminator here.
    if name == 'drawRect' || name == 'drawCircle' || name == 'drawPixel' {
        arr[Node] dargs = listOf(e, 'args')
        int plain = 4
        if name == 'drawCircle' { plain = 3 }
        if name == 'drawPixel' { plain = 2 }
        if dargs.length != plain {
            // A colour override is a `color` value, which this port
            // does not have a type for yet.
            cgUnported(`${name}() with ${dargs.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        text dfn = 'festina_draw_rect'
        if name == 'drawCircle' { dfn = 'festina_draw_circle' }
        if name == 'drawPixel' { dfn = 'festina_draw_pixel' }
        text djoined = ''
        int dq = 0
        while dq < dargs.length {
            Val dv = cgExprExpecting(dargs[dq], 'int', '')
            if CG_STUCK { return none }
            if dv.fty != 'int' {
                cgUnported(`${name}() argument of type ${dv.fty}`)
                return none
            }
            if dq > 0 { djoined = djoined + ', ' }
            djoined = djoined + `i64 ${dv.v}`
            dq++
        }
        cgOut(`  call void @${dfn}(${djoined})`)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #185: three shapes, picked by argument count --
    // semantic analysis has already confirmed exactly one matches.
    if name == 'drawImage' {
        arr[Node] iargs = listOf(e, 'args')
        text ifn = ''
        if iargs.length == 3 { ifn = 'festina_draw_image' }
        else if iargs.length == 5 { ifn = 'festina_draw_image_scaled' }
        else if iargs.length == 9 { ifn = 'festina_draw_image_region' }
        else {
            cgUnported(`drawImage() with ${iargs.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        Val iv = cgExprExpecting(iargs[0], 'img', '')
        if CG_STUCK { return none }
        text ijoined = ''
        int iq = 1
        while iq < iargs.length {
            Val nv = cgExprExpecting(iargs[iq], 'int', '')
            if CG_STUCK { return none }
            ijoined = ijoined + `, i64 ${nv.v}`
            iq++
        }
        cgOut(`  call void @${ifn}(ptr ${iv.v}${ijoined})`)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #189: reads the canvas's own backing store directly,
    // so it needs no window either -- only Cairo.
    if name == 'getPixelColor' {
        arr[Node] gargs = listOf(e, 'args')
        if gargs.length != 2 {
            cgUnported(`getPixelColor() with ${gargs.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        Val gx = cgExprExpecting(gargs[0], 'int', '')
        if CG_STUCK { return none }
        Val gy = cgExprExpecting(gargs[1], 'int', '')
        if CG_STUCK { return none }
        text gout = cgTmp()
        cgOut(`  ${gout} = call i64 @festina_get_pixel_color(i64 ${gx.v}, i64 ${gy.v})`)
        return cgVal(gout, 'i64', 'color')
    }
    if name == 'drawText' {
        arr[Node] targs2 = listOf(e, 'args')
        if targs2.length != 3 {
            cgUnported(`drawText() with ${targs2.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        Val tv = cgExprExpecting(targs2[0], 'text', '')
        if CG_STUCK { return none }
        Val txv = cgExprExpecting(targs2[1], 'int', '')
        if CG_STUCK { return none }
        Val tyv = cgExprExpecting(targs2[2], 'int', '')
        if CG_STUCK { return none }
        cgOut(`  call void @festina_draw_text(ptr ${tv.v}, i64 ${txv.v}, i64 ${tyv.v})`)
        // Cairo copies the glyphs it draws and keeps no pointer.
        cgFreeTextTemp(targs2[0], tv)
        return cgVal('0', 'void', 'void')
    }
    if name == 'measureTextWidth' || name == 'measureTextHeight' {
        arr[Node] margs2 = listOf(e, 'args')
        if margs2.length != 1 {
            cgUnported(`${name}() with ${margs2.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        Val mv = cgExprExpecting(margs2[0], 'text', '')
        if CG_STUCK { return none }
        text mfn = 'festina_measure_text_width'
        if name == 'measureTextHeight' { mfn = 'festina_measure_text_height' }
        text mout = cgTmp()
        cgOut(`  ${mout} = call i64 @${mfn}(ptr ${mv.v})`)
        cgFreeTextTemp(margs2[0], mv)
        return cgVal(mout, 'i64', 'int')
    }
    // claude.md #91: ONE argument is a `font` value -- a pointer to its
    // static record; three are the explicit parts, for a font whose
    // size is chosen at runtime.
    if name == 'changeFont' {
        arr[Node] fargs2 = listOf(e, 'args')
        if fargs2.length != 1 && fargs2.length != 3 {
            cgUnported(`changeFont() with ${fargs2.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        if fargs2.length == 1 {
            Val fv2 = cgExprExpecting(fargs2[0], 'font', '')
            if CG_STUCK { return none }
            cgOut(`  call void @festina_set_font_value(ptr ${fv2.v})`)
            return cgVal('0', 'void', 'void')
        }
        Val fpx = cgExprExpecting(fargs2[0], 'int', '')
        if CG_STUCK { return none }
        Val fst = cgExprExpecting(fargs2[1], 'text', '')
        if CG_STUCK { return none }
        Val ffa = cgExprExpecting(fargs2[2], 'text', '')
        if CG_STUCK { return none }
        cgOut(`  call void @festina_set_font(i64 ${fpx.v}, ptr ${fst.v}, ptr ${ffa.v})`)
        cgFreeTextTemp(fargs2[1], fst)
        cgFreeTextTemp(fargs2[2], ffa)
        return cgVal('0', 'void', 'void')
    }
    if name == 'lineWidth' {
        arr[Node] wargs = listOf(e, 'args')
        if wargs.length != 1 {
            cgUnported(`lineWidth() with ${wargs.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        Val wv = cgExprExpecting(wargs[0], 'int', '')
        if CG_STUCK { return none }
        cgOut(`  call void @festina_set_line_width(i64 ${wv.v})`)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #95/#135: writes the OFFSCREEN canvas, so it needs no
    // window -- this is the headless case the render() split exists
    // for. The no-argument form answers a fresh img SNAPSHOT instead of
    // writing a file, which is a different return TYPE and so a
    // different port.
    if name == 'saveCanvas' {
        arr[Node] vargs = listOf(e, 'args')
        if vargs.length > 1 {
            cgUnported(`saveCanvas() with ${vargs.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        // claude.md #135: with no path it answers a fresh img SNAPSHOT
        // of the canvas instead of writing a file -- a different return
        // TYPE, which is why it is its own branch rather than an
        // optional argument on the one below.
        if vargs.length == 0 {
            text snap = cgTmp()
            cgOut(`  ${snap} = call ptr @festina_canvas_to_image()`)
            Val snapv = cgVal(snap, 'ptr', 'img')
            snapv.fresh = true
            return snapv
        }
        Val pv = cgExprExpecting(vargs[0], 'text', '')
        if CG_STUCK { return none }
        text sout = cgTmp()
        cgOut(`  ${sout} = call i8 @festina_save_canvas(ptr ${pv.v})`)
        // Cairo reads the path inline and keeps no pointer, so a
        // temporary is the caller's to free.
        cgFreeTextTemp(vargs[0], pv)
        return cgVal(sout, 'i8', 'bool')
    }
    // claude.md #188: blankImage(w, h) -> img. Shares loadImage's own
    // reasoning for setting only the CODE flag: creating a Cairo
    // surface needs no X server, unlike drawing onto a window.
    if name == 'blankImage' {
        arr[Node] bargs = listOf(e, 'args')
        if bargs.length != 2 {
            cgUnported(`blankImage() with ${bargs.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        Val bw = cgExprExpecting(bargs[0], 'int', '')
        if CG_STUCK { return none }
        Val bh = cgExprExpecting(bargs[1], 'int', '')
        if CG_STUCK { return none }
        text bout = cgTmp()
        cgOut(`  ${bout} = call ptr @festina_blank_image(i64 ${bw.v}, i64 ${bh.v})`)
        Val bres = cgVal(bout, 'ptr', 'img')
        bres.fresh = true
        return bres
    }
    if name == 'loadImage' {
        arr[Node] largs = listOf(e, 'args')
        if largs.length != 1 {
            cgUnported(`loadImage() with ${largs.length} arguments`)
            return none
        }
        CG_USES_GRAPHICS_CODE = true
        Val lp = cgExprExpecting(largs[0], 'text', '')
        if CG_STUCK { return none }
        // Same two calls as the text-in-an-img-position case above.
        text ldec = cgTmp()
        text lout = cgTmp()
        cgOut(`  ${ldec} = call ptr @festinaDecodeImage(ptr ${lp.v})`)
        cgOut(`  ${lout} = call ptr @festina_load_image_via(ptr ${ldec}, ptr ${lp.v})`)
        // Cairo reads the PNG inline and keeps no pointer.
        cgFreeTextTemp(largs[0], lp)
        Val lres = cgVal(lout, 'ptr', 'img')
        lres.fresh = true
        return lres
    }
    // claude.md #98/#99/#146: the audio builtins. Naming any of them is
    // what makes a program USE audio, because each lives in the audio
    // translation unit -- a program that tunes the voice limit is a
    // program that plays sounds, and one that never touches audio never
    // links these in at all.
    if name == 'stopAudioPlayer' {
        arr[Node] aargs = listOf(e, 'args')
        if aargs.length > 1 {
            cgUnported(`stopAudioPlayer() with ${aargs.length} arguments`)
            return none
        }
        CG_USES_AUDIO = true
        // A bare call passes -1, the runtime's own "every channel"
        // encoding: naming no channel obviously means all of them, and
        // there is no other way to say it.
        text chan = '-1'
        if aargs.length == 1 {
            Val cvv = cgExprExpecting(aargs[0], 'int', '')
            if CG_STUCK { return none }
            chan = cvv.v
        }
        cgOut(`  call void @festina_stop_audio_player(i64 ${chan})`)
        return cgVal('0', 'void', 'void')
    }
    if name == 'isAudioPlayerPlaying' {
        arr[Node] pargs = listOf(e, 'args')
        if pargs.length != 1 {
            cgUnported(`isAudioPlayerPlaying() with ${pargs.length} arguments`)
            return none
        }
        CG_USES_AUDIO = true
        Val pcv = cgExprExpecting(pargs[0], 'int', '')
        if CG_STUCK { return none }
        text pout = cgTmp()
        cgOut(`  ${pout} = call i8 @festina_channel_is_playing(i64 ${pcv.v})`)
        return cgVal(pout, 'i8', 'bool')
    }
    if name == 'maxAudioPlayers' || name == 'setMaxAudioPlayers' {
        arr[Node] margs = listOf(e, 'args')
        CG_USES_AUDIO = true
        if name == 'maxAudioPlayers' {
            if margs.length != 0 {
                cgUnported(`maxAudioPlayers() with ${margs.length} arguments`)
                return none
            }
            text mout = cgTmp()
            cgOut(`  ${mout} = call i64 @festina_get_max_audio_players()`)
            return cgVal(mout, 'i64', 'int')
        }
        if margs.length != 1 {
            cgUnported(`setMaxAudioPlayers() with ${margs.length} arguments`)
            return none
        }
        Val mv = cgExprExpecting(margs[0], 'int', '')
        if CG_STUCK { return none }
        cgOut(`  call void @festina_set_max_audio_players(i64 ${mv.v})`)
        return cgVal('0', 'void', 'void')
    }
    if name == 'loadAudio' {
        arr[Node] largs2 = listOf(e, 'args')
        if largs2.length != 1 {
            cgUnported(`loadAudio() with ${largs2.length} arguments`)
            return none
        }
        CG_USES_AUDIO = true
        Val lpv = cgExprExpecting(largs2[0], 'text', '')
        if CG_STUCK { return none }
        text lout2 = cgTmp()
        cgOut(`  ${lout2} = call ptr @festina_load_audio(ptr ${lpv.v})`)
        // claude.md #83: the path is only fopen()'d, never kept.
        cgFreeTextTemp(largs2[0], lpv)
        Val lres2 = cgVal(lout2, 'ptr', 'aud')
        lres2.fresh = true
        return lres2
    }
    if name == 'now' && listOf(e, 'args').length == 0 {
        text nout = cgTmp()
        cgOut(`  ${nout} = call i64 @festina_now_ms()`)
        return cgVal(nout, 'i64', 'int')
    }
    // claude.md #150: `exec(args)` -- the blocking form, and the only
    // one left (claude.md #221 removed the callback form, whose
    // callback always ran on main's OS thread whichever thread
    // dispatched it). `args` is an arr[text] passed as the same header
    // pointer the runtime reads directly, and its cleanup is the
    // ordinary "release if this expression owns it, otherwise it is
    // borrowed" rule every other refcounted argument already gets.
    if name == 'exec' {
        arr[Node] eargs = listOf(e, 'args')
        if eargs.length != 1 {
            cgUnported(`exec() with ${eargs.length} arguments`)
            return none
        }
        // The element type is named rather than inferred: exec's own
        // signature is arr[text] and nothing else, so a literal
        // argument has no other reading -- while the original reaches
        // the same answer by inferring it from the first element.
        Val ev = cgExprExpecting(eargs[0], 'arr', 'text')
        if CG_STUCK { return none }
        text eout = cgTmp()
        cgOut(`  ${eout} = call i64 @festina_process_exec(ptr ${ev.v})`)
        if cgIsRefcounted(ev.fty) && cgIsOwningRefcountedSource(eargs[0]) {
            cgOut(`  call void ${cgReleaseFnFor(ev.fty, cgRelKeyVal(ev))}(ptr ${ev.v})`)
        } else {
            cgFreeTextTemp(eargs[0], ev)
        }
        return cgVal(eout, 'i64', 'int')
    }
    if name == 'formatTime' || name == 'mkdir' || name == 'ls' {
        arr[Node] fargs = listOf(e, 'args')
        arr[Val] fvals = []
        arr[text] fparts = []
        int fi = 0
        while fi < fargs.length {
            Val fa = cgExpr(fargs[fi])
            if CG_STUCK { return none }
            text fl = 'ptr'
            if fa.fty == 'int' { fl = 'i64' }
            fparts.push(`${fl} ${fa.v}`)
            fvals.push(fa)
            fi++
        }
        text fjoined = ''
        int fj = 0
        while fj < fparts.length {
            if fj > 0 { fjoined = fjoined + ', ' }
            fjoined = fjoined + fparts[fj]
            fj++
        }
        text ffn = 'festina_format_time'
        text fret = 'ptr'
        text fty2 = 'text'
        if name == 'mkdir' { ffn = 'festina_mkdir'  fret = 'i8'  fty2 = 'bool' }
        if name == 'ls' { ffn = 'festina_ls' }
        text fout = cgTmp()
        cgOut(`  ${fout} = call ${fret} @${ffn}(${fjoined})`)
        int fk = 0
        while fk < fvals.length {
            cgFreeTextTemp(fargs[fk], fvals[fk])
            fk++
        }
        if name == 'ls' { return cgArrVal(fout, 'text') }
        return cgVal(fout, fret, fty2)
    }
    if name == 'setTimeout' || name == 'setInterval' {
        arr[Node] targs = listOf(e, 'args')
        if targs.length != 2 || targs[0].kind != 'Identifier' {
            cgUnported(`${name}() with an unexpected shape`)
            return none
        }
        text cb = `@${rawText(targs[0], 'name')}`
        Val delay = cgExprExpecting(targs[1], 'int', '')
        if CG_STUCK { return none }
        CG_USES_TIMERS = true
        text tfn = 'festina_set_timeout'
        if name == 'setInterval' { tfn = 'festina_set_interval' }
        text tout = cgTmp()
        cgOut(`  ${tout} = call i64 @${tfn}(ptr ${cb}, i64 ${delay.v})`)
        return cgVal(tout, 'i64', 'int')
    }
    if name == 'clearTimeout' || name == 'clearInterval' {
        arr[Node] targs = listOf(e, 'args')
        if targs.length != 1 {
            cgUnported(`${name}() with other than one argument`)
            return none
        }
        Val id = cgExprExpecting(targs[0], 'int', '')
        if CG_STUCK { return none }
        text cfn = 'festina_clear_timeout'
        if name == 'clearInterval' { cfn = 'festina_clear_interval' }
        cgOut(`  call void @${cfn}(i64 ${id.v})`)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #32-34. This is the form whose result nobody catches:
    // the statement is prepared, its parameters bound, and run to
    // completion -- every INSERT/UPDATE/DELETE and a SELECT nobody
    // keeps. Collecting rows is a different emission reached from
    // cgExprExpecting instead, because only the DECLARED type of where
    // the result flows can say which of the two a call is.
    if name == 'sqlite' {
        if wantValue {
            cgUnported('a sqlite() result in a non-arr[Table] position')
            return none
        }
        text stmt = cgSqliteStmt(e)
        if CG_STUCK { return none }
        cgOut(`  call void @festina_sqlite_exec(ptr ${stmt})`)
        return cgVal('0', 'void', 'void')
    }
    if name == 'close' {
        arr[Node] cargs = listOf(e, 'args')
        if cargs.length != 1 {
            cgUnported('close() with other than one argument')
            return none
        }
        Val cv = cgExprExpecting(cargs[0], 'int', '')
        if CG_STUCK { return none }
        cgOut(`  call void @festina_program_exit(i64 ${cv.v})`)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #151: both take one plain int, so there is no argument
    // ownership story here at all.
    if name == 'openPort' || name == 'closePort' {
        arr[Node] pargs2 = listOf(e, 'args')
        if pargs2.length != 1 {
            cgUnported(`${name}() with other than one argument`)
            return none
        }
        CG_USES_HTTP = true
        Val pv2 = cgExpr(pargs2[0])
        if CG_STUCK { return none }
        text pfn = 'festina_open_port'
        if name == 'closePort' { pfn = 'festina_close_port' }
        cgOut(`  call void @${pfn}(i64 ${pv2.v})`)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #162: parseURL lives in CORE. It has nothing to do with
    // the HTTP server or an outbound send, so it sets no flag -- a
    // program that only ever parses a URL links none of that.
    if name == 'parseURL' {
        arr[Node] uargs = listOf(e, 'args')
        if uargs.length != 1 {
            cgUnported('parseURL() with other than one argument')
            return none
        }
        Val uv2 = cgExpr(uargs[0])
        if CG_STUCK { return none }
        Val ut = cgToText(uv2)
        if CG_STUCK { return none }
        text uout = cgTmp()
        cgOut(`  ${uout} = call ptr @festina_parse_url(ptr ${ut.v})`)
        // The ORIGINAL value, not the converted one: a text argument
        // makes the conversion a no-op and the two are the same
        // pointer, and for anything else the original is what this
        // call site allocated. That is the original's own spelling.
        cgFreeTextTemp(uargs[0], uv2)
        return cgVal(uout, 'ptr', 'url')
    }
    // claude.md #141: an INDIRECT call, through a `func[...]`-typed
    // binding rather than a declared function's own name. Checked
    // BEFORE the function table below, mirroring the original's
    // dispatch order, so a local that shadows a real global function
    // of the same name resolves to ITS OWN signature rather than
    // silently falling through to a direct call against the global it
    // shadows.
    if cgFtyOf(name) == 'func' {
        if cgSlotOf(name) != '' { return cgIndirectCall(e, name) }
    }
    // claude.md #210: a thread-private helper, reachable only from
    // inside that thread's own body and checked BEFORE the flat table
    // below -- the analyzer scopes a thread's functions as a CHILD of
    // the program's, so a private one always wins over a top-level one
    // of the same name for a call site inside that thread.
    name = cgCallName(name)
    if FN_RET[name] == null {
        cgUnported(`call to ${rawText(callee, 'name')}`)
        return none
    }
    text retF = FN_RET[name]
    arr[Node] args = listOf(e, 'args')
    arr[text] ptys = []
    if FN_PARAMS[name] != null {
        if FN_PARAMS[name] != '' { ptys = FN_PARAMS[name].split('|') }
    }
    // FN_PARAMS deliberately spells a non-scalar parameter as '' (see
    // its own comment: a `null` argument needs only enough type to
    // pick a null constant, and every non-scalar's is the same
    // pointer). A LITERAL argument needs more than that -- an array
    // literal has to know its own element type -- so the full encoded
    // signature is consulted where there is one. The two agree
    // everywhere they overlap: for a ptr-shaped parameter, an untyped
    // null and a typed one are the same constant.
    arr[text] sigPtys = []
    if FN_SIG[name] != null {
        if FN_SIG[name] != '' { sigPtys = cgSigParams(FN_SIG[name]) }
    }
    arr[text] parts = []
    arr[Val] argVals = []
    int i = 0
    while i < args.length {
        text want = ''
        text wantKey = ''
        if i < ptys.length { want = ptys[i] }
        if want == '' {
            if i < sigPtys.length {
                want = cgSigFty(sigPtys[i])
                wantKey = cgSigKey(sigPtys[i])
            }
        }
        Val a = cgExprExpecting(args[i], want, wantKey)
        if CG_STUCK { return none }
        parts.push(`${a.lty} ${a.v}`)
        argVals.push(a)
        i++
    }
    text joined = ''
    int j = 0
    while j < parts.length {
        if j > 0 { joined = joined + ', ' }
        joined = joined + parts[j]
        j++
    }
    int guarded = cgGuardCallArgs(args, argVals)
    if retF == 'void' {
        cgOut(`  call void @${name}(${joined})`)
        cgUnguardCallArgs(guarded)
        cgFreeCallArgs(args, argVals)
        return cgVal('', 'void', 'void')
    }
    text lty = cgLtyOf(retF)
    if lty == '' { lty = 'ptr' }
    text t = cgTmp()
    cgOut(`  ${t} = call ${lty} @${name}(${joined})`)
    cgUnguardCallArgs(guarded)
    cgFreeCallArgs(args, argVals)
    if retF == 'struct' { return cgStructVal(t, FN_RETKEY[name]) }
    if retF == 'arr' { return cgArrVal(t, FN_RETKEY[name]) }
    if retF == 'map' { return cgMapVal(t, FN_RETKEY[name]) }
    return cgVal(t, lty, retF)
}

// ---------------------------------------------------------------------
// Statements.

void func cgLog(args:arr[Node]) {
    if args.length != 1 {
        cgUnported('log() with other than one argument')
        return
    }
    Val a = cgExpr(args[0])
    if CG_STUCK { return }
    if a.fty == 'int' {
        cgOut(`  call void @festina_log_int(i64 ${a.v})`)
        return
    }
    if a.fty == 'float' {
        cgOut(`  call void @festina_log_float(double ${a.v})`)
        return
    }
    if a.fty == 'bool' {
        cgOut(`  call void @festina_log_bool(i8 ${a.v})`)
        return
    }
    if a.fty == 'text' {
        cgOut(`  call void @festina_log_text(ptr ${a.v})`)
        cgFreeTextTemp(args[0], a)
        return
    }
    // claude.md #256: an ascii is logged as its characters, through
    // the same rendering path ascii.toText() uses -- so the two can
    // never disagree, exactly as for blob and the containers. The
    // rendering is a fresh buffer this call owns and frees.
    if a.fty == 'ascii' {
        Val rendered = cgToText(a)
        if CG_STUCK { return }
        cgOut(`  call void @festina_log_text(ptr ${rendered.v})`)
        cgOut(`  call void @free(ptr ${rendered.v})`)
        cgReleaseOwnedReceiver(args[0], a)
        return
    }
    cgUnported(`log(${a.fty})`)
}

// claude.md #341: specification.md 11.7.4 -- the assertion as the
// report prints it, rendered from its own syntax tree.
//
// Defined over the tree rather than the source text on purpose: the
// alternative is carrying byte offsets through the lexer and onto every
// node, which buys a difference only an unusually spelled program could
// observe. Binary operators are spaced and nothing is parenthesised
// that the tree does not require, so for the expressions an assertion
// contains this IS the source spelling.
text func cgRenderExprSource(e:Node) {
    if e == null { return 'null' }
    text k = e.kind
    if k == 'NumberLit' { return fieldOf(e, 'value').raw }
    if k == 'StringLit' {
        text v = rawText(e, 'value')
        return `'${cgRenderEscapeQuotes(v)}'`
    }
    if k == 'BoolLit' { return fieldOf(e, 'value').raw }
    if k == 'NullLit' { return 'null' }
    if k == 'Identifier' { return rawText(e, 'name') }
    if k == 'BinOp' || k == 'LogicalOp' {
        text l = cgRenderExprSource(childOf(e, 'left'))
        text r = cgRenderExprSource(childOf(e, 'right'))
        return `${l} ${rawText(e, 'op')} ${r}`
    }
    if k == 'UnaryOp' {
        return rawText(e, 'op') + cgRenderExprSource(childOf(e, 'operand'))
    }
    if k == 'Member' {
        text o = cgRenderExprSource(childOf(e, 'obj'))
        if rawBool(e, 'computed') {
            return `${o}[${cgRenderExprSource(childOf(e, 'prop'))}]`
        }
        return `${o}.${rawText(e, 'prop')}`
    }
    if k == 'Call' {
        text c = cgRenderExprSource(childOf(e, 'callee'))
        arr[Node] as = listOf(e, 'args')
        text out = ''
        int i = 0
        while i < as.length {
            if i > 0 { out = out + ', ' }
            out = out + cgRenderExprSource(as[i])
            i++
        }
        return `${c}(${out})`
    }
    if k == 'TemplateLit' {
        arr[Node] parts = listOf(e, 'parts')
        arr[Node] exprs = listOf(e, 'exprs')
        text out = ''
        int i = 0
        while i < parts.length {
            // A template's literal chunks are '#str' marker nodes, and
            // their text is stored ESCAPED for the AST dump (parser.f's
            // addStr). The report wants the characters, not the dump's
            // spelling of them, so it comes back through.
            out = out + cgUnescapeDumpText(rawText(parts[i], 'v'))
            if i < exprs.length {
                out = out + '${' + cgRenderExprSource(exprs[i]) + '}'
            }
            i++
        }
        return '`' + out + '`'
    }
    // Anything else names its own kind rather than guessing: a report
    // line that says less is better than one that lies.
    return `<${k}>`
}

// The inverse of parser.f's addStr, for the one place a stored string
// is wanted as characters rather than as the dump spells them.
//
// Written with charCodeAt/toChar rather than `v[i]`, and that is a
// self-hosting constraint rather than a style: this compiler does not
// implement indexing a text, so a version using it made codegen.f a
// file the bootstrap could no longer compile -- which the coverage
// ratchet caught as 245,801 IR lines vanishing, exactly codegen.f plus
// irdumpf.f. Code in this directory has to stay inside the subset the
// thing it builds supports.
text func cgUnescapeDumpText(v:text) {
    text out = ''
    int i = 0
    while i < v.length {
        int c = v.charCodeAt(i)
        if c == 92 && i + 1 < v.length {
            int n = v.charCodeAt(i + 1)
            if n == 110 { out = out + LF_CH  i = i + 2  continue }
            if n == 116 { out = out + TAB_CH  i = i + 2  continue }
            if n == 114 { out = out + CR_CH  i = i + 2  continue }
            if n == 113 { out = out + DQUOTE_CH  i = i + 2  continue }
            if n == 92 { out = out + BSLASH_CH  i = i + 2  continue }
        }
        out = out + c.toChar()
        i++
    }
    return out
}

text func cgRenderEscapeQuotes(v:text) {
    text out = ''
    int i = 0
    while i < v.length {
        int c = v.charCodeAt(i)
        if c == 39 { out = out + BSLASH_CH + QUOTE_CH } else { out = out + c.toChar() }
        i++
    }
    return out
}

// claude.md #341: specification.md 11.7.1 -- compare the two arguments
// and record the result in the group `name` denotes.
//
// A bare `null` against a concretely-typed operand needs that operand's
// own null SENTINEL, not LLVM's `null` keyword, which is only valid IR
// for a pointer: `icmp eq i64 1, null` does not parse. The same shape
// cgBinOp already uses for `x == null`, and an assertion is one more
// position with a type on the other side to read the encoding from.
Val func cgAssertion(e:Node, name:text) {
    Val none
    arr[Node] args = listOf(e, 'args')
    Node an = args[0]
    Node en = args[1]
    Val a
    Val b
    if en.kind == 'NullLit' && an.kind != 'NullLit' {
        a = cgExpr(an)
        if CG_STUCK { return none }
        b = cgExprExpecting(en, a.fty, '')
    } else if an.kind == 'NullLit' && en.kind != 'NullLit' {
        b = cgExpr(en)
        if CG_STUCK { return none }
        a = cgExprExpecting(an, b.fty, '')
    } else {
        a = cgExpr(an)
        if CG_STUCK { return none }
        b = cgExpr(en)
    }
    if CG_STUCK { return none }
    text passed = cgTestEquality(a, b, a.fty)
    Val rendered = cgToText(a)
    text src = cgStringConst(cgRenderExprSource(e))
    text gid = cgTmp()
    cgOut(`  ${gid} = load i64, ptr @__festina_test_${name}`)
    cgOut(`  call void @festina_test_assert(i64 ${gid}, i8 ${passed}, ptr ${src}, ptr ${rendered.v})`)
    // The runtime copies what it keeps, so a fresh rendering is ours to
    // dispose of. A text argument's rendering IS the value, and freeing
    // that would free whatever the program still owns.
    if a.fty != 'text' { cgOut(`  call void @free(ptr ${rendered.v})`) }
    return cgVal(passed, 'i8', 'bool')
}

// specification.md 11.7.2: |actual - expected| <= tolerance, in the
// same group a plain call records in. `ole` is the ORDERED comparison,
// so a NaN anywhere makes it false -- which is the answer the clause
// specifies for a null actual, expected or tolerance, with no branch of
// its own, since null IS the NaN payload for float (8.2).
Val func cgAssertionNear(e:Node, name:text) {
    Val none
    arr[Node] args = listOf(e, 'args')
    Val a = cgExprExpecting(args[0], 'float', '')
    if CG_STUCK { return none }
    Val b = cgExprExpecting(args[1], 'float', '')
    if CG_STUCK { return none }
    Val t = cgExprExpecting(args[2], 'float', '')
    if CG_STUCK { return none }
    text diff = cgTmp()
    text mag = cgTmp()
    text bit = cgTmp()
    text passed = cgTmp()
    cgOut(`  ${diff} = fsub double ${a.v}, ${b.v}`)
    cgOut(`  ${mag} = call double @llvm.fabs.f64(double ${diff})`)
    cgOut(`  ${bit} = fcmp ole double ${mag}, ${t.v}`)
    cgOut(`  ${passed} = zext i1 ${bit} to i8`)
    Val rendered = cgToText(a)
    text src = cgStringConst(cgRenderExprSource(e))
    text gid = cgTmp()
    cgOut(`  ${gid} = load i64, ptr @__festina_test_${name}`)
    cgOut(`  call void @festina_test_assert(i64 ${gid}, i8 ${passed}, ptr ${src}, ptr ${rendered.v})`)
    cgOut(`  call void @free(ptr ${rendered.v})`)
    return cgVal(passed, 'i8', 'bool')
}

// claude.md #341: specification.md 11.7 -- register one group and
// store the runtime id in the global the pre-pass already declared.
// The global, not a local, because a `test` binding is reachable from
// anywhere an ordinary global value name is: a function body, a
// handler, a thread.
void func cgTestDecl(s:Node) {
    text name = rawText(s, 'name')
    Val d = cgExprExpecting(childOf(s, 'description'), 'text', '')
    if CG_STUCK { return }
    Val dt = cgToText(d)
    text gid = cgTmp()
    cgOut(`  ${gid} = call i64 @festina_test_group(ptr ${dt.v})`)
    cgOut(`  store i64 ${gid}, ptr @__festina_test_${name}`)
}

// The comparison an assertion means, for the types 11.7.1 allows:
// VALUE equality, never identity. Semantic analysis has already refused
// every type whose `==` is identity, so there is no struct or container
// case to get wrong here.
text func cgTestEquality(a:Val, b:Val, fty:text) {
    text out = cgTmp()
    if fty == 'text' || fty == 'ascii' {
        cgOut(`  ${out} = call i8 @festina_str_eq(ptr ${a.v}, ptr ${b.v})`)
        return out
    }
    text bit = cgTmp()
    if fty == 'float' {
        cgOut(`  ${bit} = fcmp oeq double ${a.v}, ${b.v}`)
    } else {
        cgOut(`  ${bit} = icmp eq ${a.lty} ${a.v}, ${b.v}`)
    }
    cgOut(`  ${out} = zext i1 ${bit} to i8`)
    return out
}

void func cgStmt(s:Node) {
    // Pure type information: the definition was emitted with the
    // module's type section and nothing reaches main.
    if s.kind == 'StructDecl' { return }
    // Pure type information too: the member list and the tagging it
    // implies were recorded with the module's own declarations, and
    // nothing reaches main where the declaration stands.
    if s.kind == 'EnumDecl' { return }
    // claude.md #140: a function declared INSIDE another function's
    // body is an ordinary global declaration that happens to be written
    // there -- the analyzer already treats it that way, and its
    // signature was registered by the same recursive pre-pass every
    // other one goes through. It is emitted HERE, where the statement
    // stands, which is what puts its definition ahead of the enclosing
    // function's in the module: the enclosing body is still being built
    // in a buffer of its own and is appended only at the end.
    //
    // Only when there IS an enclosing function. At the top level the
    // declarations pass has already emitted every one of them, and
    // emitting again here would define each twice.
    if s.kind == 'FuncDecl' {
        if CG_IN_FUNC { cgFunc(s) }
        return
    }
    // A `table` is pure schema too, but unlike a struct it reaches the
    // program at RUN time rather than at type-check time: the columns
    // recorded in cgProgram become a festina_sync_table call in
    // main's own prologue, long before __festina_main starts. Nothing
    // is owed here either way.
    if s.kind == 'TableDecl' { return }
    // claude.md #341: `test NAME = 'description'` (specification.md
    // 11.7). Nothing reaches an ordinary build at all -- 11.7.3 removes
    // every declaration and every assertion from a `festina compile`,
    // which is the half of this feature a corpus file can measure,
    // since this compiler only ever builds one. The description is not
    // evaluated either, for the same reason its assertions' arguments
    // are not: it is part of what was removed.
    if s.kind == 'TestDecl' {
        if CG_TESTS { cgTestDecl(s) }
        return
    }
    // An event handler's body was emitted with the functions; nothing
    // reaches main where the declaration stands.
    if s.kind == 'EventHandler' { return }
    // A thread's three adapters were emitted with the functions, and
    // its registration and spawn belong to main's own PROLOGUE -- so
    // nothing reaches main where the declaration itself stands.
    if s.kind == 'ThreadDecl' { return }
    // And the DatabaseURL directive, which cgProgram already lifted:
    // it is spent in main's prologue, so there is nothing left to run
    // where it was written.
    if s.kind == 'ExprStmt' {
        Node dbex = childOf(s, 'expr')
        if dbex != null {
            if dbex.kind == 'Assign' {
                Node dbtg = childOf(dbex, 'target')
                if dbtg != null {
                    if dbtg.kind == 'Identifier' {
                        if rawText(dbtg, 'name') == 'DatabaseURL' { return }
                    }
                }
            }
        }
    }

    if s.kind == 'VarDecl' {
        // `const` is a SEMANTIC rule and nothing else: it forbids
        // reassignment and freeing, both of which semantic analysis has
        // already enforced by the time anything reaches here. Codegen
        // never consults the flag at all, so a const declaration emits
        // exactly what the same declaration without it would.
        //
        // claude.md #202: `T?` is the opposite -- read here, once, and
        // carried into each branch below. Nothing about WHAT is emitted
        // depends on it; only the bookkeeping around what is emitted.
        bool manual = fieldOf(s, 'manually_managed').raw == 'true'
        text fty = cgDeclFty(s)
        if fty == '' {
            Ty dt = resolveTypeField(s, 'type_expr')
            text managed = cgManagedFty(dt)
            if managed == '' {
                cgUnported('declaration of a non-scalar type')
                return
            }
            // A managed GLOBAL with no initializer is already fully
            // described by its header in the globals section, so there
            // is nothing for main to do. With one, the declaration is
            // an ASSIGNMENT into that header: the empty one the globals
            // section already built is released and the initializer's
            // value stored over it, exactly as a later `ns = [...]`
            // would do.
            text gname = rawText(s, 'name')
            // Local or global, on exactly the rule the scalar path
            // above uses: a declaration INSIDE a function is local
            // even when it shadows a global of the same name. Reading
            // the global table alone gets that wrong, and silently --
            // `arr[Tok] toks` inside `tokenize` would resolve to
            // lexdump.f's own top-level `toks` and never get a slot at
            // all, while every later read of the name went to the
            // global. Found by porting the drivers, where a local and
            // a top-level binding first share a name.
            bool isGlobalDecl = false
            if CG_IN_FUNC == false && CG_AT_TOPLEVEL {
                if G_SLOT[gname] != null { isGlobalDecl = true }
            }
            if isGlobalDecl {
                Node ginit = childOf(s, 'init')
                if ginit == null { return }
                if cgStorableRefcounted(managed, cgEtyOf(gname)) == false {
                    cgUnported(`${managed} global of a non-scalar type`)
                    return
                }
                Val gv = cgExprExpecting(ginit, managed, cgRelKeyOf(gname))
                if CG_STUCK { return }
                if gv.fty != managed {
                    cgUnported(`initializer of type ${gv.fty} for ${managed}`)
                    return
                }
                bool gOwning = cgIsOwningRefcountedSource(ginit)
                if gv.fresh { gOwning = true }
                // claude.md #202: a manually-managed global's slot is
                // not touched by the bookkeeping at all -- no release
                // of whatever the globals section left there, no
                // retain of the new value. The STORE still happens,
                // exactly as it would without the flag.
                if manual {
                    CG_MANUAL[G_SLOT[gname]] = 1
                    cgOut(`  store ptr ${gv.v}, ptr ${G_SLOT[gname]}`)
                    return
                }
                cgStoreRefcounted(G_SLOT[gname], managed, cgRelKeyOf(gname),
                                  gv.v, gOwning)
                return
            }

            // A blob is a HANDLE, so its local is one `alloca ptr` and
            // nothing else -- no frame storage to zero, no header to
            // calloc, and no stack-versus-heap decision to make: there
            // is no payload that could live in the frame.
            // A regex is the same shape for the same reason -- and so
            // is a ROW, whose storage the runtime laid out and whose
            // local is therefore one pointer to it and nothing more.
            if managed == 'blob' || managed == 'regex' || managed == 'table'
                    || managed == 'ascii' || managed == 'img' || managed == 'aud'
                    || managed == 'http' || managed == 'socket' || managed == 'url'
                    || managed == 'enum' {
                Node binit = childOf(s, 'init')
                // The key a coercion into this position needs: an enum
                // member value has to know WHICH enum it is becoming,
                // and the declaration is the only place that says.
                text bekey = ''
                if managed == 'enum' || managed == 'table' { bekey = dt.name }
                // claude.md #176: no initializer is legal and means
                // exactly null -- there is no auto-vivify for any of
                // these, unlike a struct or a container.
                if binit == null {
                    text nslot = `%${gname}.${cgUid()}`
                    cgOut(`  ${nslot} = alloca ptr`)
                    cgOut(`  store ptr null, ptr ${nslot}`)
                    if manual { CG_MANUAL[nslot] = 1 }
                    else { cgTrackLive(managed, nslot, bekey) }
                    cgScopeRecord(gname)
                    L_SLOT[gname] = nslot
                    L_FTY[gname] = managed
                    if bekey != '' { L_SNAME[gname] = bekey }
                    return
                }
                Val bv = cgExprExpecting(binit, managed, bekey)
                if CG_STUCK { return }
                if bv.fty != managed {
                    cgUnported(`initializer of type ${bv.fty} for ${managed}`)
                    return
                }
                text bslot = `%${gname}.${cgUid()}`
                cgOut(`  ${bslot} = alloca ptr`)
                bool bOwning = cgIsOwningRefcountedSource(binit)
                if bv.fresh { bOwning = true }
                // This used to force `bOwning` true for `ascii`, on the
                // reading that the original's own asymmetry -- released
                // at scope exit, never retained at the declaration --
                // was deliberate. It was a use-after-free: `ascii b = a`
                // dropped a reference it had never taken, freeing the
                // buffer while `a` still pointed at it. The port
                // reproduced it faithfully, which is exactly what a
                // port is for, and the note is kept here rather than
                // deleted because "the original does this" is not on
                // its own a reason, and this is the case that proved it.
                // claude.md #202: `T?` never auto-retains at its
                // declaration, aliased initializer or not. The binding
                // shares whatever single reference the initializer
                // already held -- or, when that value was born fresh,
                // the one it came with -- and only an explicit `free`
                // or `clear` will ever give it back.
                if manual { bOwning = true }
                if bOwning == false {
                    cgOut(`  call void @festina_retain(ptr ${bv.v})`)
                }
                cgOut(`  store ptr ${bv.v}, ptr ${bslot}`)
                // A row's release can only be generated from its TABLE
                // name, so that is what travels with the tracking
                // entry -- the slot a struct binding uses for the same
                // purpose.
                text bkey = ''
                if managed == 'table' || managed == 'enum' { bkey = dt.name }
                // claude.md #202: and it is never tracked, so scope
                // exit walks straight past it.
                if manual { CG_MANUAL[bslot] = 1 }
                else { cgTrackLive(managed, bslot, bkey) }
                cgScopeRecord(gname)
                L_SLOT[gname] = bslot
                L_FTY[gname] = managed
                if managed == 'table' || managed == 'enum' { L_SNAME[gname] = dt.name }
                return
            }
            text declEty = ''
            if managed == 'struct' { declEty = dt.name }
            if managed == 'arr' || managed == 'map' {
                // An `arr[T]`/`map[T]` whose T is itself refcounted
                // releases every element through a generated per-element
                // cascade wrapper rather than the plain release. That is
                // its own mechanism; a scalar element type needs none of
                // it.
                declEty = cgEtyOfTy(dt)
                if declEty == '' {
                    cgUnported(`${managed} local of a non-scalar type`)
                    return
                }
                if cgStorableRefcounted(managed, declEty) == false {
                    cgUnported(`${managed} local of ${declEty}`)
                    return
                }
            }
            Node linit = childOf(s, 'init')

            // claude.md #74: THE decision escape analysis exists for.
            // A struct local no one can reach any other way lives in
            // the frame -- no refcount header, nothing to release. One
            // that escapes gets the ordinary heap header and is
            // released at scope exit like any other struct value.
            //
            // The two must be indistinguishable to a Festina program,
            // which is why the stack path stores an explicit
            // zeroinitializer: alloca does not zero and calloc does,
            // and "an unassigned field reads as its zero" is a language
            // rule, not an allocation detail.
            //
            // claude.md #81 narrows that for a container declared WITH
            // an initializer: frame storage only when the initializer
            // is a literal written right here, because only then is the
            // element count -- and so the buffer size -- known at the
            // declaration. Any other initializer (another binding, a
            // call result) aliases a value whose history this cannot
            // see, so it is always refcounted, escaping or not. The uid
            // is taken first either way, which is what keeps the
            // numbering identical across the three shapes.
            text payload = cgPayloadFor(dt)
            int uid = cgUid()
            text slot = `%${gname}.${uid}`
            text backing = `%${gname}.storage.${uid}`
            bool stackable = cgEscapes(gname) == false
            // claude.md #202: a manually-managed value is NEVER frame
            // storage, whatever escape analysis concluded. It needs a
            // stable, independently freeable heap address for as long
            // as the program might still reach it, and escaping-ness is
            // exactly the bound this compiler no longer gets to set.
            if manual { stackable = false }
            // claude.md #174: nor is an amortized array. Its whole
            // point is a buffer that outgrows what the declaration
            // could reserve, and a frame slot cannot be handed to
            // realloc.
            bool declAmor = dt.amortized
            if declAmor { stackable = false }
            if linit != null {
                // claude.md #81 covers both container literals, and
                // only a literal: the entry count of a `{ ... }` is as
                // knowable at the declaration as an array's length.
                if managed == 'arr' {
                    if linit.kind != 'ArrayLit' { stackable = false }
                } else if managed == 'map' {
                    if linit.kind != 'MapLit' { stackable = false }
                } else {
                    stackable = false
                }
            }
            if declAmor { L_AMOR[gname] = 1 }
            if linit != null && stackable {
                // The header is built straight into the frame slot:
                // zeroed first (an empty literal never writes a data
                // pointer of its own), then filled by the literal, and
                // only then published to the binding's own slot.
                cgOut(`  ${backing} = alloca ${payload}`)
                cgOut(`  store ${payload} zeroinitializer, ptr ${backing}`)
                if managed == 'arr' { cgArrayLit(linit, declEty, backing, false) }
                else { cgMapLit(linit, declEty, backing) }
                if CG_STUCK { return }
                cgOut(`  ${slot} = alloca ptr`)
                cgOut(`  store ptr ${backing}, ptr ${slot}`)
                cgTrackLive(`${managed}.stack`, slot, declEty)
            } else if linit != null {
                CG_EXPECT_AMOR = declAmor
                Val lv = cgExprExpecting(linit, managed, declEty)
                if CG_STUCK { return }
                if lv.fty != managed {
                    cgUnported(`initializer of type ${lv.fty} for ${managed}`)
                    return
                }
                bool lOwning = cgIsOwningRefcountedSource(linit)
                if lv.fresh { lOwning = true }
                // claude.md #202: no retain at the declaration and no
                // tracking afterwards -- see the blob branch above.
                if manual { lOwning = true }
                if lOwning == false {
                    cgOut(`  call void @festina_retain(ptr ${lv.v})`)
                }
                cgOut(`  ${slot} = alloca ptr`)
                cgOut(`  store ptr ${lv.v}, ptr ${slot}`)
                if manual { CG_MANUAL[slot] = 1 }
                else { cgTrackLive(managed, slot, declEty) }
            } else if stackable {
                cgOut(`  ${backing} = alloca ${payload}`)
                cgOut(`  store ${payload} zeroinitializer, ptr ${backing}`)
                cgOut(`  ${slot} = alloca ptr`)
                cgOut(`  store ptr ${backing}, ptr ${slot}`)
                // A struct's frame storage owns nothing of its OWN --
                // but its fields can: a text field's buffer is heap
                // whatever the header's storage is, so it still has to
                // be reclaimed even though nothing is ever released
                // here. A container's frame storage owns its heap data
                // buffer for the same reason.
                if managed == 'struct' {
                    if cgStructOwnsAnything(declEty) {
                        cgTrackLive('struct.stack', slot, declEty)
                    }
                }
                if managed == 'arr' { cgTrackLive('arr.stack', slot, declEty) }
                if managed == 'map' { cgTrackLive('map.stack', slot, declEty) }
            } else {
                text tagOp = ''
                if managed == 'struct' { tagOp = cgStructTag(declEty) }
                text made = cgFreshHeaderTagged(payload, tagOp)
                cgOut(`  ${slot} = alloca ptr`)
                cgOut(`  store ptr ${made}, ptr ${slot}`)
                if manual { CG_MANUAL[slot] = 1 }
                else { cgTrackLive(managed, slot, declEty) }
            }
            cgScopeRecord(gname)
            L_SLOT[gname] = slot
            L_FTY[gname] = managed
            if managed == 'struct' { L_SNAME[gname] = dt.name }
            if managed == 'arr' || managed == 'map' {
                if dt.elem != null {
                    L_ETY[gname] = cgEtyOfTy(dt)
                }
            }
            return
        }
        text name = rawText(s, 'name')
        text lty = cgLtyOf(fty)

        // Local or global? Not "inside a function": a `for` loop's
        // own variable at the TOP level is a local in
        // __festina_main, while a top-level `int n = 5` is a global.
        // What separates them is whether cgProgram registered the
        // name as a global, which it does only for declarations
        // directly in the program body. Inside a function every
        // declaration is local, even one shadowing a global name.
        bool isLocalDecl = CG_IN_FUNC
        if CG_AT_TOPLEVEL == false { isLocalDecl = true }
        if G_SLOT[name] == null { isLocalDecl = true }

        bool freshLocal = false
        text localSlot = ''
        if isLocalDecl {
            localSlot = `%${name}.${cgUid()}`
            cgOut(`  ${localSlot} = alloca ${lty}`)
            // claude.md #202: recorded before anything below consults
            // it. A scalar `T?` is a no-op either way -- there is no
            // bookkeeping for an int -- but a `text?` skips both the
            // scope-exit free and the in-place append path, which is
            // what the record is read for.
            if manual { CG_MANUAL[localSlot] = 1 }
            if fty == 'text' {
                // claude.md #243's append shadow gets storage of its
                // own and is initialized empty. The allocas are hoisted
                // to the entry block; these stores are not, so they run
                // once per execution of the declaration -- which is
                // what makes a declaration inside a loop correct.
                cgOut(`  ${localSlot}.ap = alloca ptr`)
                cgOut(`  ${localSlot}.aplen = alloca i64`)
                cgOut(`  store ptr null, ptr ${localSlot}.ap`)
                cgOut(`  store i64 0, ptr ${localSlot}.aplen`)
                if manual == false { cgTrackLiveLate('text', localSlot, '') }
            }
            freshLocal = true
        }
        Node init = childOf(s, 'init')
        if init == null {
            // No initializer: the declaration IS the whole statement,
            // so this is already "after the store" (there is none).
            if isLocalDecl { cgBindLocalDecl(s, name, fty, localSlot) }
            if fty == 'text' {
                if freshLocal && manual == false {
                    cgCleanupPush('text', cgSlotOf(name), '')
                }
            }
            return
        }
        Val v = cgExprExpecting(init, fty, '')
        if CG_STUCK { return }
        if v.fty != fty && cgNumericPair(v.fty, fty) == false {
            cgUnported(`initializer of type ${v.fty} for ${fty}`)
            return
        }
        // claude.md #298's mirror image: the name becomes visible only
        // now, AFTER its own initializer has been emitted, because an
        // initializer is resolved in the scope BEFORE this declaration.
        // Binding first only mattered for a name that genuinely
        // resolves to something else -- `func[int,int]:int cmp = cmp`
        // read the slot it was about to fill, stored that back into
        // itself, and then called it.
        if isLocalDecl { cgBindLocalDecl(s, name, fty, localSlot) }
        if fty == 'text' {
            // A fresh local's slot holds nothing yet, so there is no
            // old buffer to free and no stale append shadow to null --
            // only the owning copy and the store. A global's slot may
            // already hold a value from an earlier execution, which is
            // why it goes the long way round.
            if freshLocal {
                text owned = v.v
                if cgOwnsText(init, v) == false {
                    text o = cgTmp()
                    cgOut(`  ${o} = call ptr @festina_text_own(ptr ${owned})`)
                    owned = o
                }
                cgOut(`  store ptr ${owned}, ptr ${cgSlotOf(name)}`)
                if manual == false { cgCleanupPush('text', cgSlotOf(name), '') }
                return
            }
            cgStoreText(cgSlotOf(name), `${cgSlotOf(name)}.ap`, v,
                        cgOwnsText(init, v))
            return
        }
        cgOut(`  store ${lty} ${v.v}, ptr ${cgSlotOf(name)}`)
        return
    }

    if s.kind == 'ExprStmt' {
        cgEvalForEffect(childOf(s, 'expr'))
        return
    }

    if s.kind == 'WhileStmt' { cgWhile(s)  return }
    if s.kind == 'ForStmt' { cgFor(s)  return }
    if s.kind == 'IfStmt' { cgIf(s)  return }
    if s.kind == 'Return' { cgReturn(s)  return }
    if s.kind == 'DeleteStmt' { cgDelete(s)  return }
    if s.kind == 'FreeStmt' { cgFree(s)  return }
    if s.kind == 'TryStmt' { cgTry(s)  return }
    if s.kind == 'ThrowStmt' { cgThrow(s)  return }
    if s.kind == 'BreakStmt' || s.kind == 'ContinueStmt' {
        if CG_LOOPS.length == 0 {
            // semantic.py rejects this outside a loop, so reaching it
            // would be a compiler bug rather than bad source.
            cgUnported(`${s.kind} outside a loop`)
            return
        }
        arr[text] target = CG_LOOPS[CG_LOOPS.length - 1].split('|')
        // claude.md #74: everything declared since this loop's body
        // began is freed BEFORE leaving, exactly as reaching the body's
        // natural end would. Continuing still exits this iteration's
        // own scopes, even though the loop itself carries on.
        cgFreeFrom(target[2].toInt())
        text to = target[0]
        if s.kind == 'BreakStmt' { to = target[1] }
        cgOut(`  br label %${to}`)
        CG_TERM = true
        return
    }

    cgUnported(`statement ${s.kind}`)
}

// An expression evaluated for its effect and not its value -- a bare
// statement, or a `for` loop's update clause, which is an expression
// in the grammar rather than a statement.
void func cgEvalForEffect(ex:Node) {
    if ex == null {
        cgUnported('empty expression statement')
        return
    }
    if ex.kind == 'Call' {
        Node callee = childOf(ex, 'callee')
        if callee != null && callee.kind == 'Identifier'
                && rawText(callee, 'name') == 'log' {
            cgLog(listOf(ex, 'args'))
            return
        }
        Val r = cgCall(ex, false)
        if CG_STUCK { return }
        // A discarded result this statement OWNS is provably the
        // value's only reference -- nothing else can hold a call's
        // fresh +1 yet -- so releasing it here frees it outright and is
        // correct rather than merely conservative. Only an owning
        // source reaches this: a bare identifier or field read as a
        // statement allocates nothing of its own.
        if cgIsRefcounted(r.fty) {
            if cgIsOwningRefcountedSource(ex) || r.fresh {
                cgOut(`  call void ${cgReleaseFnFor(r.fty, cgRelKeyVal(r))}(ptr ${r.v})`)
            }
        } else {
            cgFreeTextTemp(ex, r)
        }
        return
    }
    if ex.kind == 'Assign' {
        cgAssign(ex)
        return
    }
    if ex.kind == 'PostfixOp' {
        cgPostfix(ex)
        return
    }
    cgUnported(`expression statement ${ex.kind}`)
}

// Opens the database and brings every declared table's schema up to
// the source's. Nothing at all for a program with no `table`, which is
// what keeps a program that never queries free of SQLite entirely.
//
// The order the three string constants are interned in is observable,
// because they are numbered: each table's column NAMES first, then its
// column TYPES, and only then the table's own name -- which is the
// order the original's own call site evaluates them in, the arrays
// being built by a helper called before the name is asked for.
// Everything a sqlite() call does before its two forms diverge: the
// SQL evaluated, the connection loaded, the statement prepared, the
// caller's temporary freed, and the parameters bound.
text func cgSqliteStmt(e:Node) {
    arr[Node] qargs = listOf(e, 'args')
    if qargs.length == 0 || qargs.length > 2 {
        cgUnported('sqlite() with an unexpected argument count')
        return ''
    }
    CG_USES_SQLITE = true
    Val sql = cgExprExpecting(qargs[0], 'text', '')
    if CG_STUCK { return '' }
    text db = cgTmp()
    cgOut(`  ${db} = load ptr, ptr ${CG_CUR_DB}`)
    text stmt = cgSqlitePrepare(qargs[0], sql.v, db)
    // claude.md #83: prepare COMPILES the SQL rather than keeping the
    // string, so a template built for this call is the caller's to
    // free the moment the statement exists.
    cgFreeTextTemp(qargs[0], sql)
    if qargs.length == 2 {
        cgSqliteBind(qargs[1], stmt)
        if CG_STUCK { return '' }
    }
    return stmt
}

// The collecting form. The runtime hands back a count and a plain
// buffer of row pointers -- one 8-byte pointer per row, which is
// already exactly the layout an arr[T] data pointer expects when T is
// pointer-shaped -- so there is nothing to repack: a fresh header is
// built around the buffer as it stands.
//
// The result is FRESH in the strongest sense: nothing else references
// it yet, the same way an array literal's own header is fresh.
// claude.md #112: the STRUCT counterpart of cgTableArrays -- column
// name and type globals derived from a struct's own fields, so the
// collection can match result columns to them by name exactly as it
// does for a table. That is what gives an aliased or computed column a
// declared landing spot: `SELECT count(*) AS total` matches a field
// named `total`, where a table's declared columns can never be renamed
// to chase a query's aliases.
//
// Field types are restricted to what a query can actually produce. A
// struct with an arr/map/struct field can hold one in ordinary code but
// cannot receive one from sqlite, and the refusal says which field.
bool func cgQueryStructArrays(sname:text) {
    if CG_QARRAYS[sname] != null { return true }
    arr[text] fnames = []
    if SF_NAMES[sname] != '' { fnames = SF_NAMES[sname].split('|') }
    text namePtrs = ''
    text typePtrs = ''
    int i = 0
    while i < fnames.length {
        text fk = `${sname}.${fnames[i]}`
        text ffty = SF_FTY[fk]
        if ffty == 'img' { CG_USES_GRAPHICS_CODE = true }
        if ffty == 'aud' { CG_USES_AUDIO = true }
        if ffty != 'int' && ffty != 'float' && ffty != 'bool'
                && ffty != 'text' && ffty != 'blob'
                && ffty != 'img' && ffty != 'aud' {
            cgUnported(`a sqlite() result into a ${ffty} field`)
            return false
        }
        if i > 0 {
            namePtrs = namePtrs + ', '
            typePtrs = typePtrs + ', '
        }
        namePtrs = namePtrs + `ptr ${cgStringConst(fnames[i])}`
        typePtrs = typePtrs + `ptr ${cgStringConst(ffty)}`
        i++
    }
    CG_QARRAYS[sname] = 1
    CG_EXTRA.push(`@${sname}.qcols = private constant [${fnames.length} x ptr] [${namePtrs}]`)
    CG_EXTRA.push(`@${sname}.qtypes = private constant [${fnames.length} x ptr] [${typePtrs}]`)
    return true
}

// One flat row turned into a real, refcounted struct instance --
// generated once per struct type.
//
// A collected row is `ncols` eight-byte cells; a struct is a named LLVM
// type with natural offsets and a refcount header in front. Rather than
// teach every downstream reader a second layout, the row is converted
// ONCE, right after collection: each cell is loaded at the field's own
// LLVM type -- the raw eight bytes hold an i64, a double's bits or a
// pointer, and little-endian is what lets an i8 bool read its low byte,
// the same read a table row's own member access does -- and stored at
// the field's real offset.
//
// A pointer field TRANSFERS ownership: the struct owns it now, and only
// the row buffer itself is freed. This is the row's only freer other
// than the release cascade -- a struct-query row is converted here
// exactly once and never enters the refcounted world at all, so nothing
// can alias it before this runs.
//
// The presence mask is dropped on purpose. `undefined()` is a TABLE-ROW
// question, and an instance built from a query is an ordinary struct,
// indistinguishable from one built by hand: an unmatched column simply
// reads null.
text func cgRowToStructFn(sname:text) {
    text fn = `@__festina_rowtostruct_${sname}`
    if CG_ROWCONV[sname] != null { return fn }
    CG_ROWCONV[sname] = 1
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define ptr ${fn}(ptr %row) {`)
    cgBlockLabel('entry')
    // Untagged, which is the original's own shape here: a struct built
    // from a query row is never a pure-struct enum member in any
    // program that can reach this path, and the conversion writes the
    // plain header by hand.
    text payload = cgFreshHeader(`%struct.${sname}`)
    arr[text] fnames = []
    if SF_NAMES[sname] != '' { fnames = SF_NAMES[sname].split('|') }
    int i = 0
    while i < fnames.length {
        text fk = `${sname}.${fnames[i]}`
        text flty = SF_LTY[fk]
        text slot = cgTmp()
        cgOut(`  ${slot} = getelementptr i8, ptr %row, i64 ${i * 8}`)
        text v = cgTmp()
        cgOut(`  ${v} = load ${flty}, ptr ${slot}`)
        text fp = cgTmp()
        cgOut(`  ${fp} = getelementptr %struct.${sname}, ptr ${payload}, i32 0, i32 ${SF_IDX[fk]}`)
        cgOut(`  store ${flty} ${v}, ptr ${fp}`)
        i++
    }
    // claude.md #265: the row buffer starts one word before the payload
    // pointer, because every row carries a refcount header now.
    text base = cgTmp()
    cgOut(`  ${base} = getelementptr i8, ptr %row, i64 -8`)
    cgOut(`  call void @free(ptr ${base})`)
    cgOut(`  ret ptr ${payload}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return fn
}

// `arr[SomeStruct] q = sqlite(...)`. The whole table pipeline --
// prepare, bind, name-matched collection -- and one extra step at the
// end, where each flat row becomes a struct in place.
Val func cgSqliteCollectStruct(e:Node, sname:text) {
    Val none
    text stmt = cgSqliteStmt(e)
    if CG_STUCK { return none }
    if cgQueryStructArrays(sname) == false { return none }
    arr[text] fnames = []
    if SF_NAMES[sname] != '' { fnames = SF_NAMES[sname].split('|') }
    text nSlot = cgTmp()
    cgOut(`  ${nSlot} = alloca i64`)
    text dataSlot = cgTmp()
    cgOut(`  ${dataSlot} = alloca ptr`)
    // claude.md #188: want_rowid is 0 -- a struct query result is not a
    // table row and has no `.rowid` cell for the conversion to read.
    cgOut(`  call void @festina_sqlite_collect_rows(ptr ${stmt}, i32 ${fnames.length}, ptr @${sname}.qtypes, ptr @${sname}.qcols, ptr ${nSlot}, ptr ${dataSlot}, i8 0)`)
    text nv = cgTmp()
    cgOut(`  ${nv} = load i64, ptr ${nSlot}`)
    text dv = cgTmp()
    cgOut(`  ${dv} = load ptr, ptr ${dataSlot}`)

    text conv = cgRowToStructFn(sname)
    int uid = cgUid()
    text iSlot = cgTmp()
    cgOut(`  ${iSlot} = alloca i64`)
    cgOut(`  store i64 0, ptr ${iSlot}`)
    text condL = cgLabel(`rowconv.cond${uid}`)
    text bodyL = cgLabel(`rowconv.body${uid}`)
    text endL = cgLabel(`rowconv.end${uid}`)
    cgOut(`  br label %${condL}`)
    cgBlockLabel(condL)
    text iv = cgTmp()
    cgOut(`  ${iv} = load i64, ptr ${iSlot}`)
    text more = cgTmp()
    cgOut(`  ${more} = icmp slt i64 ${iv}, ${nv}`)
    cgOut(`  br i1 ${more}, label %${bodyL}, label %${endL}`)
    cgBlockLabel(bodyL)
    text slotP = cgTmp()
    cgOut(`  ${slotP} = getelementptr ptr, ptr ${dv}, i64 ${iv}`)
    text rowV = cgTmp()
    cgOut(`  ${rowV} = load ptr, ptr ${slotP}`)
    text conv2 = cgTmp()
    cgOut(`  ${conv2} = call ptr ${conv}(ptr ${rowV})`)
    cgOut(`  store ptr ${conv2}, ptr ${slotP}`)
    text nxt = cgTmp()
    cgOut(`  ${nxt} = add i64 ${iv}, 1`)
    cgOut(`  store i64 ${nxt}, ptr ${iSlot}`)
    cgOut(`  br label %${condL}`)
    cgBlockLabel(endL)

    text header = cgFreshHeader('%struct._FestinaArray')
    text lenP = cgTmp()
    cgOut(`  ${lenP} = getelementptr %struct._FestinaArray, ptr ${header}, i32 0, i32 0`)
    cgOut(`  store i64 ${nv}, ptr ${lenP}`)
    text dataP = cgTmp()
    cgOut(`  ${dataP} = getelementptr %struct._FestinaArray, ptr ${header}, i32 0, i32 1`)
    cgOut(`  store ptr ${dv}, ptr ${dataP}`)
    Val r = cgArrVal(header, sname)
    r.fresh = true
    return r
}

Val func cgSqliteCollect(e:Node, tname:text) {
    Val none
    text stmt = cgSqliteStmt(e)
    if CG_STUCK { return none }
    cgTableArrays(tname)
    int n = TBL_NCOLS[tname]
    text nSlot = cgTmp()
    cgOut(`  ${nSlot} = alloca i64`)
    text dataSlot = cgTmp()
    cgOut(`  ${dataSlot} = alloca ptr`)
    // claude.md #188: want_rowid is 1 here and only here -- a
    // table-shaped row carries a `.rowid` slot, a struct-query row
    // does not.
    cgOut(`  call void @festina_sqlite_collect_rows(ptr ${stmt}, i32 ${n}, ptr @${tname}.types, ptr @${tname}.cols, ptr ${nSlot}, ptr ${dataSlot}, i8 1)`)
    text nv = cgTmp()
    cgOut(`  ${nv} = load i64, ptr ${nSlot}`)
    text dv = cgTmp()
    cgOut(`  ${dv} = load ptr, ptr ${dataSlot}`)
    text header = cgFreshHeader('%struct._FestinaArray')
    text lenP = cgTmp()
    cgOut(`  ${lenP} = getelementptr %struct._FestinaArray, ptr ${header}, i32 0, i32 0`)
    cgOut(`  store i64 ${nv}, ptr ${lenP}`)
    text dataP = cgTmp()
    cgOut(`  ${dataP} = getelementptr %struct._FestinaArray, ptr ${header}, i32 0, i32 1`)
    cgOut(`  store ptr ${dv}, ptr ${dataP}`)
    Val r = cgArrVal(header, tname)
    r.fresh = true
    return r
}

// claude.md #113: a SQL string that cannot change is compiled into
// sqlite bytecode ONCE, through a private slot of this call site's
// own, exactly the way a regex literal's automaton is cached. Anything
// dynamic keeps the per-call prepare, because the same site can see
// different SQL each time.
text func cgSqlitePrepare(sqlNode:Node, sqlVal:text, dbVal:text) {
    text stmt = cgTmp()
    if sqlNode.kind == 'StringLit' {
        text slot = `@__festina_stmtcache_${cgUid()}`
        CG_EXTRA.push(`${slot} = private global ptr null`)
        cgOut(`  ${stmt} = call ptr @festina_sqlite_prepare_cached(ptr ${dbVal}, ptr ${sqlVal}, ptr ${slot})`)
        return stmt
    }
    cgOut(`  ${stmt} = call ptr @festina_sqlite_prepare(ptr ${dbVal}, ptr ${sqlVal})`)
    return stmt
}

// claude.md #33's own example binds [1, 'Patrick'] -- two types in one
// list, which no arr[T] value can hold. So the parameter list is call
// SYNTAX rather than an argument: a literal array whose elements are
// each bound by their own compile-time type, which sidesteps the
// conflict instead of loosening arr[T] itself.
void func cgSqliteBind(paramsNode:Node, stmt:text) {
    if paramsNode.kind != 'ArrayLit' {
        cgUnported('sqlite() parameters that are not a literal array')
        return
    }
    arr[Node] els = listOf(paramsNode, 'elements')
    int i = 0
    while i < els.length {
        // sqlite3_bind_* parameters are 1-indexed.
        int idx = i + 1
        if els[i].kind == 'NullLit' {
            cgOut(`  call void @festina_sqlite_bind_null(ptr ${stmt}, i32 ${idx})`)
            i++
            continue
        }
        Val pv = cgExpr(els[i])
        if CG_STUCK { return }
        if pv.fty == 'int' {
            cgOut(`  call void @festina_sqlite_bind_int(ptr ${stmt}, i32 ${idx}, i64 ${pv.v})`)
        } else if pv.fty == 'float' {
            cgOut(`  call void @festina_sqlite_bind_float(ptr ${stmt}, i32 ${idx}, double ${pv.v})`)
        } else if pv.fty == 'text' {
            cgOut(`  call void @festina_sqlite_bind_text(ptr ${stmt}, i32 ${idx}, ptr ${pv.v})`)
            // Bound with SQLITE_TRANSIENT, so sqlite has its own copy
            // by the time this returns and a temporary is both safe
            // and necessary to free right here.
            cgFreeTextTemp(els[i], pv)
        } else if pv.fty == 'bool' {
            // claude.md #30: bool is a SQLite INTEGER, same as int.
            text z = cgTmp()
            cgOut(`  ${z} = zext i8 ${pv.v} to i64`)
            cgOut(`  call void @festina_sqlite_bind_int(ptr ${stmt}, i32 ${idx}, i64 ${z})`)
        } else if pv.fty == 'blob' || pv.fty == 'img' || pv.fty == 'aud' {
            // claude.md #101/#109: all three bind as their own encoded
            // BYTES, so a query stores the file rather than a pointer.
            // They read naturally as one branch rather than as a
            // special case: each is "content plus the bytes it came
            // from", so each stores its bytes. Only the accessor and
            // the feature flag differ -- a blob's lives in the core
            // runtime and needs no flag at all.
            text bfn = 'festina_blob_bytes'
            if pv.fty == 'img' {
                bfn = 'festina_image_bytes'
                CG_USES_GRAPHICS_CODE = true
            }
            if pv.fty == 'aud' {
                bfn = 'festina_audio_bytes'
                CG_USES_AUDIO = true
            }
            text lenSlot = cgTmp()
            cgOut(`  ${lenSlot} = alloca i64`)
            cgOut(`  store i64 0, ptr ${lenSlot}`)
            text dataP = cgTmp()
            cgOut(`  ${dataP} = call ptr @${bfn}(ptr ${pv.v}, ptr ${lenSlot})`)
            text blen = cgTmp()
            cgOut(`  ${blen} = load i64, ptr ${lenSlot}`)
            cgOut(`  call void @festina_sqlite_bind_blob(ptr ${stmt}, i32 ${idx}, ptr ${dataP}, i64 ${blen})`)
        } else {
            cgUnported(`sqlite() parameter of type ${pv.fty}`)
            return
        }
        i++
    }
}

void func cgSyncTables() {
    if TBL_ORDER.length == 0 && CG_USES_SQLITE == false { return }
    // claude.md #70: the directive's own expression, evaluated HERE --
    // before festina_db_open, and so before __festina_main runs any
    // other global's initializer. Without one the default path is the
    // whole answer.
    text url = ''
    if CG_DB_URL != null {
        Val uv = cgExprExpecting(CG_DB_URL, 'text', '')
        if CG_STUCK { return }
        url = uv.v
    } else {
        url = cgStringConst('festina.sqlite')
    }
    cgOut(`  %db = call ptr @festina_db_open(ptr ${url})`)
    cgOut('  store ptr %db, ptr @__festina_db')
    int ti = 0
    while ti < TBL_ORDER.length {
        text tn = TBL_ORDER[ti]
        int n = TBL_NCOLS[tn]
        cgTableArrays(tn)
        text tnConst = cgStringConst(tn)
        cgOut(`  call void @festina_sync_table(ptr %db, ptr ${tnConst}, ptr @${tn}.cols, ptr @${tn}.types, i32 ${n})`)
        ti++
    }
}

// The two column globals a table needs, emitted ONCE however many
// places ask for them -- a second definition of the same LLVM global
// name would not link.
//
// Where they are emitted from is not fixed, and that is the point: a
// SELECT collected in the program's body asks first and interns the
// column strings there, leaving only the table's own name for the
// sync call in main's prologue to intern. A program that only declares
// a table interns everything in the prologue. Constants are numbered,
// so the difference is visible in the output and cannot be papered
// over by emitting them somewhere convenient.
void func cgTableArrays(tname:text) {
    if TBL_ARRAYS[tname] != null { return }
    TBL_ARRAYS[tname] = 1
    int n = TBL_NCOLS[tname]
    arr[text] cnames = TBL_COLS[tname].split('|')
    arr[text] ctypes = TBL_TYPES[tname].split('|')
    text namePtrs = ''
    text typePtrs = ''
    int ci = 0
    while ci < n {
        if ci > 0 { namePtrs = namePtrs + ', ' }
        namePtrs = namePtrs + `ptr ${cgStringConst(cnames[ci])}`
        ci++
    }
    int cj = 0
    while cj < n {
        if cj > 0 { typePtrs = typePtrs + ', ' }
        typePtrs = typePtrs + `ptr ${cgStringConst(ctypes[cj])}`
        cj++
    }
    CG_EXTRA.push(`@${tname}.cols = private constant [${n} x ptr] [${namePtrs}]`)
    CG_EXTRA.push(`@${tname}.types = private constant [${n} x ptr] [${typePtrs}]`)
}

void func cgPushFrame() {
    CG_FRAME.push(CG_LIVE.length)
}

// Makes a scalar local's name visible. Split out of the declaration
// path because WHEN it is called is the whole point: everything a
// declaration emits happens first, and only then does the name start
// resolving to this slot. See the caller's own comment.
// ---------------------------------------------------------------------
// Block scope.
//
// A local declared inside a block stops existing where the block does.
// That used to be approximated by never removing one at all, which is
// right for every program where a nested name is unique -- and wrong
// the moment one shadows something. `Box b` inside a loop, under a
// top-level `Shape b`, read as a Box for the rest of the program.
//
// So each declaration records what the name meant BEFORE it, and the
// block puts every one of them back on the way out. Nothing is copied
// wholesale: only the names a block actually binds are touched, and an
// empty marker restores "was not bound at all".
arr[text] CG_SCOPE_NAMES = []
arr[text] CG_SCOPE_SLOT = []
arr[text] CG_SCOPE_FTY = []
arr[text] CG_SCOPE_SNAME = []
arr[text] CG_SCOPE_ETY = []
arr[int] CG_SCOPE_AMOR = []

void func cgScopeRecord(name:text) {
    CG_SCOPE_NAMES.push(name)
    text ps = ''
    if L_SLOT[name] != null { ps = L_SLOT[name] }
    CG_SCOPE_SLOT.push(ps)
    text pf = ''
    if L_FTY[name] != null { pf = L_FTY[name] }
    CG_SCOPE_FTY.push(pf)
    text pn = ''
    if L_SNAME[name] != null { pn = L_SNAME[name] }
    CG_SCOPE_SNAME.push(pn)
    text pe = ''
    if L_ETY[name] != null { pe = L_ETY[name] }
    CG_SCOPE_ETY.push(pe)
    int pa = 0
    if L_AMOR[name] != null { pa = 1 }
    CG_SCOPE_AMOR.push(pa)
}

// Everything bound since `mark` goes back to what it was. A slot that
// was empty before means the name was not bound at all, so the entry is
// removed outright rather than set to a sentinel some later lookup
// would have to know about.
void func cgScopeRestore(mark:int) {
    while CG_SCOPE_NAMES.length > mark {
        int i = CG_SCOPE_NAMES.length - 1
        text name = CG_SCOPE_NAMES[i]
        if CG_SCOPE_SLOT[i] == '' { delete L_SLOT[name] }
        else { L_SLOT[name] = CG_SCOPE_SLOT[i] }
        if CG_SCOPE_FTY[i] == '' { delete L_FTY[name] }
        else { L_FTY[name] = CG_SCOPE_FTY[i] }
        if CG_SCOPE_SNAME[i] == '' { delete L_SNAME[name] }
        else { L_SNAME[name] = CG_SCOPE_SNAME[i] }
        if CG_SCOPE_ETY[i] == '' { delete L_ETY[name] }
        else { L_ETY[name] = CG_SCOPE_ETY[i] }
        if CG_SCOPE_AMOR[i] == 0 { delete L_AMOR[name] }
        else { L_AMOR[name] = 1 }
        CG_SCOPE_NAMES.pop()
        CG_SCOPE_SLOT.pop()
        CG_SCOPE_FTY.pop()
        CG_SCOPE_SNAME.pop()
        CG_SCOPE_ETY.pop()
        CG_SCOPE_AMOR.pop()
    }
}

void func cgBindLocalDecl(s:Node, name:text, fty:text, slot:text) {
    cgScopeRecord(name)
    L_SLOT[name] = slot
    L_FTY[name] = fty
    // A func binding's signature rides in the element-type slot, the
    // same place a container's element type does.
    if fty == 'func' { L_ETY[name] = cgFuncSig(resolveTypeField(s, 'type_expr')) }
}

// Frees every live value from `downTo` onward. A `return` passes 0, so
// it unwinds every frame at once; a block's natural end passes its own
// base and unwinds just itself.
// A live entry is '<kind>|<slot>'. `text` is freed outright
// (claude.md #83: copy-on-alias, no refcount); a struct/arr[T]/map[T]
// binding holds a counted reference and is released instead.
// The element type travels with the entry, because the release a
// container gets depends on it: a container of a type that owns
// something needs a generated cascade rather than the generic call,
// and by scope-exit time the binding's own name is long gone.
void func cgTrackLive(kind:text, slot:text, ety:text) {
    cgTrackLiveLate(kind, slot, ety)
    cgCleanupPush(kind, slot, ety)
}

// The two halves, separately, for the one binding whose push is not
// emitted where its tracking is recorded. A text LOCAL's push comes
// after the initializer's own store, because the original tracks a
// local only once its whole declaration statement has been emitted --
// while a PARAMETER's comes before, its binding store being the last
// thing that happens. The difference is visible and neither order is
// derivable from the other, so both are spelled out.
void func cgTrackLiveLate(kind:text, slot:text, ety:text) {
    CG_LIVE.push(`${kind}|${slot}|${ety}`)
}

void func cgCleanupPush(kind:text, slot:text, ety:text) {
    // claude.md #236: when the program has a `try` to reach, every
    // binding is ALSO registered on the runtime's per-thread cleanup
    // stack as it is bound, paired with a generated function that
    // releases it THROUGH ITS SLOT. festina_throw then releases every
    // entry pushed since the catching frame -- this function's locals
    // since the try, and every intermediate frame's on the call chain,
    // which no generated code here could ever reach.
    //
    // The push happens after the slot holds its value, and the unwind
    // function reads the SLOT at throw time rather than the value at
    // binding time -- so a local reassigned before the throw releases
    // what it holds then, and one nulled by `free` releases nothing.
    //
    // A program with no `try` pays nothing: a throw there is fail(),
    // and the IR is unchanged.
    if CG_HAS_TRY {
        cgOut(`  call void @festina_cleanup_push(ptr ${slot}, ptr ${cgUnwindFn(kind, ety)})`)
    }
}

// claude.md #157: not a local at all -- a marker in the live list that
// pops the runtime's own catch-frame stack. Every exit from a try body
// (normal fallthrough, return, break, continue) reaches it through the
// same scope-exit walk every local does, which is what makes
// festina_try_pop need exactly one emission site.
void func cgTrackTryFrame() {
    CG_LIVE.push('try.frame||')
}

// The release of ONE live entry, through a slot -- shared by the
// ordinary scope-exit walk and by the per-kind unwind functions
// festina_throw calls from the runtime, so the two can never disagree
// about what releasing a binding means.
map[text] CG_UNWIND = {}

text func cgUnwindFn(kind:text, ety:text) {
    text key = `${kind}|${ety}`
    if CG_UNWIND[key] != null { return CG_UNWIND[key] }
    text name = `@__festina_unwind_${cgUid()}`
    CG_UNWIND[key] = name

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${name}(ptr %slot) {`)
    cgBlockLabel('entry')
    cgReleaseTracked(kind, '%slot', ety)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

// Returns whether this entry was a real local -- a try-frame marker is
// not one, and the count of REAL releases is what the matching
// cleanup-stack pop is sized from.
bool func cgFreeOne(entry:text) {
    arr[text] parts = entry.split('|')
    if parts[0] == 'try.frame' {
        // claude.md #157: a throw must never pop the very catch frame
        // it may be about to unwind INTO -- festina_throw looks up and
        // pops exactly the frame it jumps to, at runtime. Popping it
        // here first, in code that always runs, would make a
        // perfectly-caught throw read as uncaught.
        if CG_SKIP_TRY_POP == false { cgOut('  call void @festina_try_pop()') }
        return false
    }
    cgReleaseTracked(parts[0], parts[1], parts[2])
    return true
}

// The release of ONE tracked binding, given its kind, its slot and the
// element/struct key that travels with it. Split out of cgFreeOne so a
// generated unwind function can run the IDENTICAL release through the
// same slot -- if the two ever disagreed about what releasing a
// binding means, a throw would free something differently from the way
// an ordinary scope exit does.
void func cgReleaseTracked(kind:text, slot:text, ety:text) {
    arr[text] parts = [kind, slot, ety]
    text t = cgTmp()
    cgOut(`  ${t} = load ptr, ptr ${slot}`)

    // claude.md #83: text is copied on alias and freed outright.
    if kind == 'text' {
        cgOut(`  call void @free(ptr ${t})`)
        return
    }
    // A heap-backed binding hands back its counted reference. Each
    // container type has its own release, because each knows a
    // different thing about what it owns.
    if cgIsRefcounted(kind) {
        cgOut(`  call void ${cgReleaseFnFor(kind, parts[2])}(ptr ${t})`)
        return
    }

    // A frame-allocated container still owns a HEAP data buffer: the
    // header lives in the frame, the elements never do. So there is no
    // reference to release and exactly one buffer to free.
    //
    // The array path loads the length it does not use. That is the
    // original's output, not an oversight of this port's -- the same
    // sequence releases each element first when the element type is
    // refcounted, and the load is hoisted above that branch.
    // claude.md #78: the storage is in the frame and is never freed,
    // and there is no refcount to drop -- but every field reference it
    // holds still has an owner going away.
    if kind == 'struct.stack' {
        cgReleaseStructFields(t, parts[2])
        return
    }
    if kind == 'arr.stack' {
        text lenP = cgTmp()
        cgOut(`  ${lenP} = getelementptr %struct._FestinaArray, ptr ${t}, i32 0, i32 0`)
        text lenV = cgTmp()
        cgOut(`  ${lenV} = load i64, ptr ${lenP}`)
        text dataP = cgTmp()
        cgOut(`  ${dataP} = getelementptr %struct._FestinaArray, ptr ${t}, i32 0, i32 1`)
        text dataV = cgTmp()
        cgOut(`  ${dataV} = load ptr, ptr ${dataP}`)
        // The header is in the frame and is never freed, but the
        // elements' own claims still have to be given back -- which is
        // what the length loaded just above is for. A scalar element
        // owns nothing, so for one the load really is unused
        // (decisions.md #301) and only the buffer is freed.
        if cgElemOwnsSomething(parts[2]) {
            cgReleaseArrayElements(dataV, lenV, cgElemReleaseFn(parts[2]), cgElemLty(parts[2]))
        }
        cgOut(`  call void @free(ptr ${dataV})`)
        return
    }
    if kind == 'map.stack' {
        text entP = cgTmp()
        cgOut(`  ${entP} = getelementptr %struct._FestinaMap, ptr ${t}, i32 0, i32 1`)
        text entV = cgTmp()
        cgOut(`  ${entV} = load ptr, ptr ${entP}`)
        text nP = cgTmp()
        cgOut(`  ${nP} = getelementptr %struct._FestinaMap, ptr ${t}, i32 0, i32 2`)
        text nV = cgTmp()
        cgOut(`  ${nV} = load i64, ptr ${nP}`)
        // The header is in the frame, but the VALUES are not, and a
        // map's entries layout is opaque to codegen the way an array's
        // flat buffer is not -- there is nothing to walk. So the same
        // for_each-and-trampoline the generated cascade uses runs
        // inline here, before the entries buffer is freed. A scalar
        // value owns nothing and needs none of it.
        if cgElemOwnsSomething(parts[2]) {
            text tramp = cgMapReleaseTrampoline(parts[2])
            cgOut(`  call void @festina_map_for_each(ptr ${entV}, i64 ${nV}, ptr ${tramp})`)
        }
        cgOut(`  call void @festina_map_free_entries(ptr ${entV}, i64 ${nV})`)
        return
    }
}

// Frees every live value from the frame at `downTo` up to the
// innermost, INNERMOST FRAME FIRST -- and within each frame in
// declaration order.
//
// Both halves are measured rather than reasoned about, and they point
// opposite ways, which is exactly why guessing gets it wrong. Inside
// one frame the frees run in declaration order; ACROSS frames the
// innermost runs first, so an outer text local is freed after an inner
// struct one declared later than it. The original says the order never
// affects correctness -- each release is independent -- and that is
// true and beside the point: this port has to produce the same TEXT,
// and the two orders renumber every temp from the first divergence on.
void func cgFreeFrom(downTo:int) {
    // Frame boundaries at or above downTo, innermost last.
    arr[int] bounds = []
    int f = 0
    while f < CG_FRAME.length {
        if CG_FRAME[f] > downTo { bounds.push(CG_FRAME[f]) }
        f++
    }
    int popped = 0
    int hi = CG_LIVE.length
    int b = bounds.length - 1
    while b >= 0 {
        int lo = bounds[b]
        int i = lo
        while i < hi {
            if cgFreeOne(CG_LIVE[i]) { popped++ }
            i++
        }
        hi = lo
        b = b - 1
    }
    int i2 = downTo
    while i2 < hi {
        if cgFreeOne(CG_LIVE[i2]) { popped++ }
        i2++
    }
    // claude.md #236: these locals' own cleanup-stack entries go with
    // them. One count-based call for the whole walk: entries are pushed
    // in binding order and this walk releases frames newest-first, so
    // what it released is always the top of the runtime's stack.
    if popped > 0 {
        if CG_HAS_TRY {
            cgOut(`  call void @festina_cleanup_pop_n(i64 ${popped})`)
        }
    }
}

// Closes the innermost frame. No frees when the block already ended in
// a terminator: a `return` has freed everything itself, and emitting
// them again would be a double free.
void func cgPopFrame() {
    int base = CG_FRAME[CG_FRAME.length - 1]
    if CG_TERM == false { cgFreeFrom(base) }
    while CG_LIVE.length > base { CG_LIVE.pop() }
    CG_FRAME.pop()
}

// Runs a block's statements and leaves CG_TERM saying whether it ended
// in a terminator. Reset on entry so the answer is about THIS block and
// not one a sibling already closed.
void func cgBlockInto(b:Node) {
    CG_TERM = false
    cgPushFrame()
    // Every statement in here is inside a NESTED scope, whatever the
    // enclosing one was. That matters for one thing only: a declaration
    // directly in the program body is a global, and one inside a block
    // at the top level is a local in main even when the two share a
    // name. Testing the global table alone cannot tell them apart, and
    // got it wrong the first time a loop declared a `Box b` under a
    // top-level `Shape b`.
    bool wasTop = CG_AT_TOPLEVEL
    CG_AT_TOPLEVEL = false
    int scopeMark = CG_SCOPE_NAMES.length
    arr[Node] body = cgBlockStmts(b)
    int i = 0
    while i < body.length {
        // Cleared per statement, not per file: see CG_STUCK's own
        // comment for why collapsing the two flags made the blocker
        // table lie three times over.
        CG_STUCK = false
        cgStmt(body[i])
        i++
    }
    CG_AT_TOPLEVEL = wasTop
    cgScopeRestore(scopeMark)
    cgPopFrame()
}

// An `if` always emits all three blocks, even with no `else` -- the
// else block then holds nothing but the branch to the end. Matching
// that matters: skipping it would renumber every label after it.
void func cgIf(s:Node) {
    Val c = cgExpr(childOf(s, 'test'))
    if CG_STUCK { return }
    text thenL = cgLabel('if.then')
    text elseL = cgLabel('if.else')
    text endL = cgLabel('if.end')
    text t = cgTmp()
    cgOut(`  ${t} = icmp ne i8 ${c.v}, 0`)
    cgOut(`  br i1 ${t}, label %${thenL}, label %${elseL}`)
    cgBlockLabel(thenL)
    cgBlockInto(childOf(s, 'then'))
    bool thenTerm = CG_TERM
    if CG_TERM == false { cgOut(`  br label %${endL}`) }
    cgBlockLabel(elseL)
    CG_TERM = false
    Node orelse = childOf(s, 'orelse')
    if orelse != null {
        if orelse.kind == 'Block' {
            cgBlockInto(orelse)
        } else {
            cgStmt(orelse)
        }
    }
    bool elseTerm = CG_TERM
    if CG_TERM == false { cgOut(`  br label %${endL}`) }
    // When BOTH arms end in a terminator nothing can reach the end
    // block, so it is never emitted -- the label is still allocated
    // (which is why the numbering does not shift), it simply names no
    // block, and the `if` itself terminates whatever contains it.
    //
    // Emitting it anyway is what this port used to do, and it cost an
    // unreachable `if.endN: br label %if.endM` block per occurrence
    // plus a wrong CG_TERM for the enclosing statement. Nothing in the
    // corpus had the shape until a chained `else if` whose every arm
    // returned was written, so the difference sat unmeasured -- see
    // decisions.md #323 and the `if-both-arms-terminate` canary.
    if thenTerm && elseTerm {
        CG_TERM = true
        return
    }
    cgBlockLabel(endL)
    // The end block itself falls through, so whatever follows the `if`
    // is reachable regardless of what the arms did.
    CG_TERM = false
}

// Labels in allocation order cond, body, update, end -- so the branch
// out of the condition names an `end` whose number is higher than the
// update block's.
void func cgFor(s:Node) {
    cgStmt(childOf(s, 'init'))
    if CG_STUCK { return }
    text condL = cgLabel('for.cond')
    text bodyL = cgLabel('for.body')
    text updateL = cgLabel('for.update')
    text endL = cgLabel('for.end')
    cgOut(`  br label %${condL}`)
    cgBlockLabel(condL)
    Val c = cgExpr(childOf(s, 'test'))
    if CG_STUCK { return }
    text t = cgTmp()
    cgOut(`  ${t} = icmp ne i8 ${c.v}, 0`)
    cgOut(`  br i1 ${t}, label %${bodyL}, label %${endL}`)
    cgBlockLabel(bodyL)
    CG_LOOPS.push(`${updateL}|${endL}|${CG_LIVE.length}`)
    cgBlockInto(childOf(s, 'body'))
    CG_LOOPS.pop()
    if CG_TERM == false { cgOut(`  br label %${updateL}`) }
    cgBlockLabel(updateL)
    cgEvalForEffect(childOf(s, 'update'))
    cgOut(`  br label %${condL}`)
    cgBlockLabel(endL)
    CG_TERM = false
}

bool func cgNumericPair(a:text, b:text) {
    if a == 'int' && b == 'float' { return true }
    if a == 'float' && b == 'int' { return true }
    return false
}

text func cgDeclFty(d:Node) {
    Ty t = resolveTypeField(d, 'type_expr')
    if t == null { return '' }
    // claude.md #141: a `func[...]` binding is scalar-shaped -- one
    // immortal pointer, never retained, tracked or released -- so it
    // belongs here with the primitives rather than with the managed
    // types, whatever its arity.
    if t.kind == 'func' {
        if cgFuncSig(t) == '' { return '' }
        return 'func'
    }
    // claude.md #195: the `worker:thread` parameter every `on message`
    // handler takes. Scalar-shaped for exactly the reason a `func`
    // binding is -- one immortal pointer, never retained or released.
    if t.kind == 'thread' { return 'thread' }
    if t.kind != 'prim' { return '' }
    if t.name == 'color' { return 'color' }
    if t.name == 'font' { return 'font' }
    if t.name == 'int' { return 'int' }
    if t.name == 'float' { return 'float' }
    if t.name == 'bool' { return 'bool' }
    if t.name == 'text' { return 'text' }
    return ''
}

// Storing into a `text` binding. claude.md #83: text is copied on
// alias and freed outright rather than refcounted, so a store owns a
// fresh buffer (festina_text_own) and frees whatever the slot held.
//
// The `.ap` shadow is claude.md #243's in-place append tracking: a
// plain store invalidates it, so it is nulled on the way through. The
// ordering is load-old, own-new, free-old, null-ap, store-new, and it
// is load-then-own-then-free rather than free-then-own because the new
// value may be derived from the old one.
void func cgStoreText(slot:text, apSlot:text, v:Val, owning:bool) {
    text old = cgTmp()
    cgOut(`  ${old} = load ptr, ptr ${slot}`)
    text val = v.v
    if owning == false {
        text owned = cgTmp()
        cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${val})`)
        val = owned
    }
    cgOut(`  call void @free(ptr ${old})`)
    cgOut(`  store ptr null, ptr ${apSlot}`)
    cgOut(`  store ptr ${val}, ptr ${slot}`)
}

// ---------------------------------------------------------------------
// claude.md #243: in-place text append.
//
// `s = `${s}x`` and `s = s + x` used to compile like every other
// concatenation -- a fresh buffer of the combined length, both operands
// copied, the old one freed -- which is O(n^2) in bytes moved for a
// string built one piece at a time. Instead the assignment's own old
// value is handed to festina_text_append, which grows it in place. What
// makes that sound is the rule the whole text model rests on
// (claude.md #83): a text binding's buffer is exclusively its own, so
// consuming it inside the very assignment that was about to free it
// changes nothing anyone else can observe.
//
// The length is what the compiler carries. Every text slot has a
// {pointer, length} shadow beside it; an append writes the new length
// there and records which buffer it belongs to, and the next append
// trusts that length only if the binding STILL holds that exact
// pointer. Every other store clears the pointer shadow, so a remembered
// length can never outlive the buffer it described.

// Whether a piece is safe to evaluate in the middle of an append: it
// must not call user code (which could reassign the target underneath)
// and must not read the target again (whose buffer moves the moment it
// grows).
bool func cgAppendSimple(e:Node, targetName:text) {
    if e == null { return false }
    if e.kind == 'Identifier' { return rawText(e, 'name') != targetName }
    if e.kind == 'StringLit' { return true }
    if e.kind == 'NumberLit' { return true }
    if e.kind == 'BoolLit' { return true }
    if e.kind == 'Member' {
        if fieldOf(e, 'computed').raw == 'true' { return false }
        return cgAppendSimple(childOf(e, 'obj'), targetName)
    }
    return false
}

// The pieces to append, in order, when `target = v` is an append onto
// `target`. An EMPTY answer means "not an append" -- there is no shape
// this recognizes that would produce no pieces, so the two cases need
// no separate signal.
//
// A const piece is carried as parser.f's own '#str' marker node, the
// same way TemplateLit.parts already holds its literal halves, so one
// list can hold both kinds without a parallel array of tags.
arr[Node] func cgAppendPieces(targetName:text, v:Node) {
    arr[Node] no = []
    arr[Node] pieces = []
    if v == null { return no }

    if v.kind == 'TemplateLit' {
        arr[Node] parts = listOf(v, 'parts')
        arr[Node] exprs = listOf(v, 'exprs')
        if exprs.length == 0 { return no }
        if parts.length == 0 { return no }
        // The template must START with the target and nothing else:
        // `` `${s}x` `` appends, `` `a${s}` `` does not.
        if rawText(parts[0], 'v') != '' { return no }
        Node first = exprs[0]
        if first.kind != 'Identifier' { return no }
        if rawText(first, 'name') != targetName { return no }
        if parts.length > 1 {
            text p1 = rawText(parts[1], 'v')
            if p1 != '' { pieces.push(mkStr(p1)) }
        }
        int i = 1
        while i < exprs.length {
            if cgAppendSimple(exprs[i], targetName) == false { return no }
            pieces.push(exprs[i])
            if i + 1 < parts.length {
                text nx = rawText(parts[i + 1], 'v')
                if nx != '' { pieces.push(mkStr(nx)) }
            }
            i++
        }
        return pieces
    }

    if v.kind == 'BinOp' {
        if rawText(v, 'op') != '+' { return no }
        // `s + a + b` parses left-associatively, so the chain is
        // collected right to left and then walked back.
        arr[Node] chain = []
        Node cur = v
        while cur != null && cur.kind == 'BinOp' && rawText(cur, 'op') == '+' {
            chain.push(childOf(cur, 'right'))
            cur = childOf(cur, 'left')
        }
        if cur == null { return no }
        if cur.kind != 'Identifier' { return no }
        if rawText(cur, 'name') != targetName { return no }
        int k = chain.length - 1
        while k >= 0 {
            if cgAppendSimple(chain[k], targetName) == false { return no }
            pieces.push(chain[k])
            k--
        }
        return pieces
    }

    return no
}

void func cgEmitAppendAssign(slot:text, pieces:arr[Node]) {
    text ptrSlot = `${slot}.ap`
    text lenSlot = `${slot}.aplen`
    text old = cgTmp()
    cgOut(`  ${old} = load ptr, ptr ${slot}`)
    text remembered = cgTmp()
    cgOut(`  ${remembered} = load ptr, ptr ${ptrSlot}`)
    text rememberedLen = cgTmp()
    cgOut(`  ${rememberedLen} = load i64, ptr ${lenSlot}`)
    text same = cgTmp()
    cgOut(`  ${same} = icmp eq ptr ${old}, ${remembered}`)
    // -1 means "measure it": the runtime never trusts the length for
    // bounds -- capacity always comes from the allocator -- so a
    // remembered length that no longer applies can only ever
    // mis-position bytes inside the allocation, never outside it.
    // `knownLen`, not the obvious `known`: bootstrap/semantic.f
    // exports `bool func known(s:Scope, name:text)`, and a local that
    // shadows a function name misresolves inside a template -- the
    // same trap `at` set in cgFieldPtr, hit a second time in one
    // session. See todo.md.
    text knownLen = cgTmp()
    cgOut(`  ${knownLen} = select i1 ${same}, i64 ${rememberedLen}, i64 -1`)

    text cur = old
    text curLen = knownLen
    int i = 0
    while i < pieces.length {
        text pieceVal = ''
        bool owned = false
        if isStrType(pieces[i]) {
            pieceVal = cgStringConst(rawText(pieces[i], 'v'))
        } else {
            Val a = cgExpr(pieces[i])
            if CG_STUCK { return }
            owned = a.fty != 'text'
            if a.fty == 'text' { owned = cgOwnsText(pieces[i], a) }
            Val p = cgToText(a)
            if CG_STUCK { return }
            pieceVal = p.v
        }
        text grown = cgTmp()
        cgOut(`  ${grown} = call ptr @festina_text_append(ptr ${cur}, i64 ${curLen}, ptr ${pieceVal}, i64 -1, ptr ${lenSlot})`)
        if owned { cgOut(`  call void @free(ptr ${pieceVal})`) }
        text newLen = cgTmp()
        cgOut(`  ${newLen} = load i64, ptr ${lenSlot}`)
        cur = grown
        curLen = newLen
        i++
    }
    cgOut(`  store ptr ${cur}, ptr ${slot}`)
    cgOut(`  store ptr ${cur}, ptr ${ptrSlot}`)
}

// `xs[i] = v`: the slot, then the value, then the store. The slot is
// computed first because the index and the data pointer are part of the
// TARGET, and an index expression's own side effects run before the
// value's -- the same left-to-right rule every other assignment follows.
void func cgIndexAssign(e:Node, target:Node) {
    Val obj = cgExpr(childOf(target, 'obj'))
    if CG_STUCK { return }
    if obj.fty == 'map' {
        if obj.ety == '' {
            cgUnported('assignment into a map of a non-scalar type')
            return
        }
        // The key, then the value, and only then the header GEPs the
        // set itself needs -- the original resolves the target's own
        // parts first, so a key expression's side effects precede the
        // value's.
        MapKey k = cgMapKey(childOf(target, 'prop'))
        if CG_STUCK { return }
        Node mvalue = childOf(e, 'value')
        Val v = cgExprExpecting(mvalue, obj.ety, '')
        if CG_STUCK { return }
        if cgValIsElem(v, obj.ety) == false {
            cgUnported(`assigning ${v.fty} into a map of ${obj.ety}`)
            return
        }
        cgMapSet(obj.v, obj.ety, k.v, v.v, k.owned, cgMapValOwns(obj.ety, mvalue, v))
        return
    }
    if obj.fty != 'arr' {
        cgUnported(`assignment through an index on ${obj.fty}`)
        return
    }
    if obj.ety == '' {
        cgUnported('assignment into an array of a non-scalar type')
        return
    }
    Val idx = cgExpr(childOf(target, 'prop'))
    if CG_STUCK { return }
    if idx.fty != 'int' {
        cgUnported(`array index of type ${idx.fty}`)
        return
    }
    text elemLty = cgElemLty(obj.ety)
    text dataP = cgTmp()
    cgOut(`  ${dataP} = getelementptr %struct._FestinaArray, ptr ${obj.v}, i32 0, i32 1`)
    text dataV = cgTmp()
    cgOut(`  ${dataV} = load ptr, ptr ${dataP}`)
    text slot = cgTmp()
    cgOut(`  ${slot} = getelementptr ${elemLty}, ptr ${dataV}, i64 ${idx.v}`)
    Node valueNode = childOf(e, 'value')
    Val v = cgExprExpectingElem(valueNode, obj.ety)
    if CG_STUCK { return }
    if cgValIsElem(v, obj.ety) == false {
        cgUnported(`assigning ${v.fty} into an array of ${obj.ety}`)
        return
    }
    text stored = v.v
    if cgElemIsRefcounted(obj.ety) {
        // A refcounted element: the slot's old value is read, the new
        // one takes its reference, the store happens, and only THEN is
        // the old one released -- claude.md #120's store-before-release
        // again, so a cycle trial never finds the slot still pointing
        // at the value whose count it just dropped.
        text old = cgTmp()
        cgOut(`  ${old} = load ptr, ptr ${slot}`)
        bool eOwning = cgIsOwningRefcountedSource(valueNode)
        if v.fresh { eOwning = true }
        if eOwning == false {
            cgOut(`  call void @festina_retain(ptr ${stored})`)
        }
        cgOut(`  store ${elemLty} ${stored}, ptr ${slot}`)
        cgOut(`  call void ${cgElemReleaseFn(obj.ety)}(ptr ${old})`)
        return
    }
    if obj.ety == 'text' {
        // Unlike a literal's fresh buffer, this slot already holds
        // something, so the old value is reclaimed -- and read BEFORE
        // the copy is made, since `xs[i] = xs[i]` must not free the
        // buffer it is about to copy from.
        text old = cgTmp()
        cgOut(`  ${old} = load ptr, ptr ${slot}`)
        if cgOwnsText(valueNode, v) == false {
            text o = cgTmp()
            cgOut(`  ${o} = call ptr @festina_text_own(ptr ${stored})`)
            stored = o
        }
        cgOut(`  call void @free(ptr ${old})`)
    }
    cgOut(`  store ${elemLty} ${stored}, ptr ${slot}`)
}

void func cgAssign(e:Node) {
    Node target = childOf(e, 'target')
    if target != null && target.kind == 'Member' {
        if fieldOf(target, 'computed').raw == 'true' {
            cgIndexAssign(e, target)
            return
        }
        // The object and its GEP come first, then the value -- the
        // order festina/codegen.py's own _emit_assign uses, because it
        // resolves the target's type before emitting the value so an
        // array-literal right-hand side can pick its element type from
        // context.
        Val fp = cgFieldPtr(target)
        if CG_STUCK { return }
        if fp.fty == 'text' {
            // The slot already holds something, so the old buffer is
            // reclaimed -- and read BEFORE the copy is made, so
            // `p.name = p.name` cannot free what it is about to copy.
            // A plain free here, not festina_free_z: the zeroing form
            // is the SCOPE-EXIT rule (decisions.md #284), and an
            // overwrite is not a scope exit.
            // The VALUE first, then the old contents: the original
            // resolves the target's address, emits the value, and only
            // then reads what the slot held. Reading the old value
            // first gives identical behaviour and different temp
            // numbers from there on -- which is the whole diff.
            Node fvalue = childOf(e, 'value')
            Val fv = cgExprExpecting(fvalue, 'text', '')
            if CG_STUCK { return }
            text old = cgTmp()
            cgOut(`  ${old} = load ptr, ptr ${fp.v}`)
            text stored = fv.v
            if cgOwnsText(fvalue, fv) == false {
                text o = cgTmp()
                cgOut(`  ${o} = call ptr @festina_text_own(ptr ${stored})`)
                stored = o
            }
            cgOut(`  call void @free(ptr ${old})`)
            cgOut(`  store ptr ${stored}, ptr ${fp.v}`)
            return
        }
        // claude.md #332: a weak field stores the BLOCK, and takes no
        // reference -- that is the whole meaning of the modifier. The
        // indirection that was there before is dropped, after the store
        // rather than before it, for the same reason the refcounted
        // path below defers its release.
        if fp.isWeak {
            Node wvalue = childOf(e, 'value')
            Val wv = cgExprExpecting(wvalue, fp.fty, cgRelKeyVal(fp))
            if CG_STUCK { return }
            text wblk = cgTmp()
            cgOut(`  ${wblk} = call ptr @festina_weak_ref(ptr ${wv.v})`)
            text wold = cgTmp()
            cgOut(`  ${wold} = load ptr, ptr ${fp.v}`)
            cgOut(`  store ptr ${wblk}, ptr ${fp.v}`)
            cgOut(`  call void @festina_weak_drop(ptr ${wold})`)
            return
        }
        if cgIsRefcounted(fp.fty) {
            Node rvalue = childOf(e, 'value')
            Val rv = cgExprExpecting(rvalue, fp.fty, cgRelKeyVal(fp))
            if CG_STUCK { return }
            text old = cgTmp()
            cgOut(`  ${old} = load ptr, ptr ${fp.v}`)
            bool owning = cgIsOwningRefcountedSource(rvalue)
            if rv.fresh { owning = true }
            if owning == false {
                cgOut(`  call void @festina_retain(ptr ${rv.v})`)
            }
            // claude.md #120: the release of the overwritten value is
            // DEFERRED until after the store. A cycle trial run by that
            // release must never find the field still pointing at the
            // value whose count it has just dropped -- which is why
            // this one path stores first, where a plain binding
            // assignment releases first.
            cgOut(`  store ptr ${rv.v}, ptr ${fp.v}`)
            cgOut(`  call void ${cgReleaseFnFor(fp.fty, cgRelKeyVal(fp))}(ptr ${old})`)
            return
        }
        // claude.md #141: `func`, `font` and `color` join the plain
        // store. All three are scalar-shaped and IMMORTAL -- a function
        // pointer and a font record both live for the process, and a
        // colour is a packed integer -- so none of them has a reference
        // to claim or an old value to release, which is the only thing
        // the refcounted path above exists to do. Only `func` was
        // actually needed (a struct holding a callback, which is what
        // cases/arrow_numbering.f is built on); the other two are the
        // same shape and were refused for no reason beyond never having
        // been reached.
        if fp.fty != 'int' && fp.fty != 'float' && fp.fty != 'bool'
                && fp.fty != 'func' && fp.fty != 'font' && fp.fty != 'color' {
            cgUnported(`assignment to a ${fp.fty} field`)
            return
        }
        Val fv = cgExprExpecting(childOf(e, 'value'), fp.fty, '')
        if CG_STUCK { return }
        cgOut(`  store ${fp.lty} ${fv.v}, ptr ${fp.v}`)
        return
    }
    if target == null || target.kind != 'Identifier' {
        cgUnported('assignment to a non-identifier target')
        return
    }
    text name = rawText(target, 'name')
    text slot = cgSlotOf(name)
    text fty = cgFtyOf(name)
    if slot == '' || cgLtyOf(fty) == '' {
        cgUnported(`assignment to ${name}`)
        return
    }
    Node value = childOf(e, 'value')

    // Checked BEFORE the value is emitted: the append path consumes the
    // target's own old buffer instead of building a new one, so the
    // ordinary emission must not have happened yet.
    //
    // claude.md #202: a manually-managed `text?` is not eligible. The
    // append path rewrites the buffer the binding holds, which is a
    // decision about a value this compiler no longer owns.
    if fty == 'text' && CG_MANUAL[slot] == null {
        arr[Node] pieces = cgAppendPieces(name, value)
        if pieces.length > 0 {
            cgEmitAppendAssign(slot, pieces)
            return
        }
    }

    // claude.md #174: `x = []` on an amortized array builds an amortized
    // header, which only the target's declared type can say.
    if fty == 'arr' { CG_EXPECT_AMOR = cgAmorOf(name) }
    Val v = cgExprExpecting(value, fty, cgRelKeyOf(name))
    if CG_STUCK { return }
    if fty == 'text' {
        // A manually-managed text still copies and frees on
        // reassignment: `text?` hands over the SCOPE-EXIT release, not
        // the copy-on-alias rule (claude.md #83) that makes a text
        // binding's buffer exclusively its own. The two are
        // independent, and only the first is what `?` names.
        cgStoreText(slot, `${slot}.ap`, v, cgOwnsText(value, v))
        return
    }
    if cgIsRefcounted(fty) {
        if cgStorableRefcounted(fty, cgEtyOf(name)) == false {
            cgUnported(`assignment to a ${fty} of a non-scalar type`)
            return
        }
        bool owning = cgIsOwningRefcountedSource(value)
        if v.fresh { owning = true }
        // claude.md #202: the slot is not touched by the bookkeeping --
        // no release of what it held, no retain of what replaces it.
        // The store itself still runs, exactly as it would without the
        // flag.
        if CG_MANUAL[slot] != null {
            cgOut(`  store ptr ${v.v}, ptr ${slot}`)
            return
        }
        cgStoreRefcounted(slot, fty, cgRelKeyOf(name), v.v, owning)
        return
    }
    cgOut(`  store ${cgLtyOf(fty)} ${v.v}, ptr ${slot}`)
}

// claude.md #79/#80: a refcounted binding hands its old reference back
// and takes one on the new value. Retain BEFORE release, because the
// two can be the same object -- `g = g` releasing first would drop the
// last reference to the value it is about to store.
//
// An owning source already holds a fresh +1 that nothing else
// references, so it is stored directly; anything else (another
// binding, a field read) is shared and needs its own count.
//
// **A container whose elements own something is refused here**, not
// released with the generic call. `map[text]`'s release is a GENERATED
// per-type cascade (`@__festina_release_map_1`), not
// `@festina_release_map`, and the difference is invisible in the IR
// until the wrong one leaks every value in the table. A global of such
// a type was harmless while nothing could assign to it -- a global is
// never released -- and stopped being harmless the moment literals
// gave it an initializer.
//
// PURE, deliberately. Calling cgReleaseFnFor here instead would work
// and be wrong: generating a cascade takes a uid and a batch of temp
// numbers, so asking "could this be released?" would consume the names
// the original hands to whatever comes next. It cost an afternoon's
// worth of off-by-sixteen temp numbers to notice.
bool func cgStorableRefcounted(fty:text, ety:text) {
    if cgIsFuncElem(ety) { return true }
    if fty == 'struct' || fty == 'blob' || fty == 'regex' { return true }
    // A handle, a row or an enum: one pointer, and nothing to say
    // about elements, so there is no element type for the question
    // below to be about.
    if fty == 'ascii' || fty == 'table' || fty == 'img' || fty == 'aud' { return true }
    if fty == 'enum' || fty == 'http' || fty == 'socket' || fty == 'url' { return true }
    if ety == '' { return false }
    if ety == 'int' || ety == 'float' || ety == 'bool' { return true }
    return cgElemOwnsSomething(ety)
}

// The Val for one element read out of a container, given the element
// type. A nested container's element is itself a container, so it
// needs its own fty and its own element type rather than the scalar
// shape every other element read has.
Val func cgElemVal(v:text, ety:text) {
    if cgIsFuncElem(ety) { return cgFuncVal(v, cgFuncElemSig(ety)) }
    if SF_NAMES[ety] != null { return cgStructVal(v, ety) }
    if TBL_COLS[ety] != null { return cgTableVal(v, ety) }
    if cgIsNestedElem(ety) {
        text kf = cgKeyFty(ety)
        if kf == 'arr' { return cgArrVal(v, cgKeyEty(ety)) }
        return cgMapVal(v, cgKeyEty(ety))
    }
    return cgVal(v, cgElemLty(ety), ety)
}

void func cgStoreRefcounted(slot:text, fty:text, ety:text, v:text, owning:bool) {
    text old = cgTmp()
    cgOut(`  ${old} = load ptr, ptr ${slot}`)
    if owning == false {
        cgOut(`  call void @festina_retain(ptr ${v})`)
    }
    cgOut(`  call void ${cgReleaseFnFor(fty, ety)}(ptr ${old})`)
    cgOut(`  store ptr ${v}, ptr ${slot}`)
}

// Whether an expression already hands back a buffer nothing else
// holds, so storing it needs no copy. A string literal is NOT one: it
// is a pointer into .rodata that every use of that literal shares.
// claude.md #79: whether an expression's value is a fresh reference
// nothing else holds yet, so a binding can take it without its own
// retain. A call result is -- every refcounted-value-returning path
// hands back a +1. Anything else (another binding, a field read) is
// shared.
// The release each refcounted kind gets. They are NOT
// interchangeable: an array's knows to reclaim its data buffer, a
// map's its entry table. Getting this wrong leaks the payload while
// looking perfectly correct, which is how it was caught -- a global
// arr[T] assignment released its old value with the struct one.
//
// And the generic one is only right when an ELEMENT has nothing of its
// own to give back. `@festina_release_array` frees the buffer and the
// header; it knows nothing about what the slots hold. A container of a
// type that owns something needs a cascade generated for it -- see
// cgReleaseArrayFn.
text func cgReleaseFn(fty:text) {
    if fty == 'arr' { return '@festina_release_array' }
    if fty == 'map' { return '@festina_release_map' }
    if fty == 'blob' { return '@festina_blob_release' }
    // claude.md #118: regfree on the last reference. A cached
    // /pattern/ literal is immortal and no-ops through here, which is
    // what lets `free` on a binding that aliases one be safe.
    if fty == 'regex' { return '@festina_regex_free' }
    // claude.md #256: frees at payload-16, the base of the
    // {length, refcount} header -- never at the payload the rest of
    // the program sees.
    if fty == 'ascii' { return '@festina_ascii_release' }
    // claude.md #118: destruction has real work to do for both -- an
    // img owns a Cairo surface, its bytes and its path; an aud stops
    // every channel still playing the clip before freeing its PCM.
    if fty == 'img' { return '@festina_image_free' }
    if fty == 'aud' { return '@festina_audio_free' }
    // A parsed URL owns the component buffers it was split into, so it
    // has a destructor of its own rather than the generic release.
    if fty == 'url' { return '@festina_release_url' }
    // claude.md #162: an http value holds its own url, method, headers
    // and body, so there is real content to free. A socket handle is
    // the opposite -- {refcount, conn_id} and nothing else, because the
    // connection itself is torn down independently of any handle.
    if fty == 'http' { return '@festina_release_http' }
    if fty == 'socket' { return '@festina_release_conn_handle' }
    return '@festina_release'
}

// Whether a container of this element type can use the generic
// release. A scalar element owns nothing; a `text` one owns a buffer.
bool func cgIsRefcounted(fty:text) {
    if fty == 'regex' { return true }
    if fty == 'ascii' { return true }
    if fty == 'img' || fty == 'aud' { return true }
    // claude.md #151/#162: an http or socket handle, and a parsed URL.
    // Releasing one of the first two frees the tiny handle and nothing
    // about the CONNECTION, which the connection table owns.
    if fty == 'http' || fty == 'socket' || fty == 'url' { return true }
    // claude.md #176: both representations own a reference to whatever
    // they currently hold, so an enum value needs the identical
    // retain-on-alias, release-on-reassignment treatment.
    if fty == 'enum' { return true }
    // claude.md #265: a row is reference counted, so a row an array
    // gave out survives the array it came from.
    if fty == 'table' { return true }
    return fty == 'struct' || fty == 'arr' || fty == 'map' || fty == 'blob'
}

// Whether a container of this element type can use the generic
// release. A scalar element owns nothing; a `text` one owns a buffer;
// a STRUCT one owns a whole reference, whatever its own fields are.
bool func cgElemOwnsSomething(ety:text) {
    // A function value owns nothing: a declared function is immortal
    // for the process, so a container of them has no cascade at all.
    if cgIsFuncElem(ety) { return false }
    if ety == 'text' { return true }
    // A NESTED container element owns a whole reference, whatever it
    // holds -- an `arr[arr[int]]`'s slots are counted values even
    // though `int` owns nothing. The element type is spelled with the
    // same `arr:T` key #311 introduced, so a colon is what
    // distinguishes one from a scalar or a struct name.
    if cgIsNestedElem(ety) { return true }
    // A refcounted HANDLE element -- a blob, a regex -- owns a whole
    // reference exactly as a struct element does. It is retained on
    // store and has to be released here, and the plain container
    // release would drop every one of them on the floor: an
    // `arr[blob]` that escaped, was reassigned or was returned leaked
    // one open file handle per element, for as long as the array
    // lived.
    if cgIsRefcounted(ety) { return true }
    // A ROW element owns whatever its own text/blob columns hold, and
    // its allocation besides. Checked by name against the table
    // registry, since a table name and a struct name look alike here.
    if TBL_COLS[ety] != null { return true }
    return SF_NAMES[ety] != null
}

// Whether this element type is itself a container. The key spelling is
// the test: `arr:int`, `map:text`. A struct element is a bare name and
// a scalar is a bare word, so neither can be mistaken for one.
bool func cgIsNestedElem(ety:text) {
    if ety == '' { return false }
    // A FUNCTION element carries its whole signature, which has colons
    // of its own -- and a zero-argument one has exactly the two parts
    // this test looks for. Checked first, so the two spellings cannot
    // be mistaken for each other.
    if cgIsFuncElem(ety) { return false }
    return ety.split(':').length == 2
}

// claude.md #141: `arr[func[int]:int]` and `map[func[T]:U]`. A function
// value is scalar-shaped and IMMORTAL -- one pointer, never retained,
// tracked or released -- so it rides every generic element path
// unchanged. What it does need is its own SIGNATURE, because an element
// read has nowhere else to get one from and a call through it has
// nothing to spell its argument and return types with.
//
// Spelled `func!<sig>`: `!` appears in no signature, unlike the colon
// the `arr:T` nested-container key already uses.
bool func cgIsFuncElem(ety:text) {
    if ety == '' { return false }
    return ety.startsWith('func!')
}

text func cgFuncElemSig(ety:text) {
    return ety.slice(5, ety.length)
}

// The LLVM type of one element. Every non-scalar is a pointer to its
// own storage, so a struct element is a `ptr` whatever its layout.
// Whether an emitted value is of this element type. A struct value's
// own `fty` is the tag `struct` while an element type is the struct's
// NAME, so the two are never directly comparable.
bool func cgValIsElem(v:Val, ety:text) {
    if cgIsFuncElem(ety) { return v.fty == 'func' }
    if SF_NAMES[ety] != null { return v.fty == 'struct' && v.sname == ety }
    // A row's element type is its TABLE name, so the value's own fty
    // ('table') never equals it -- the name is in `sname`, exactly as
    // a struct's is.
    if TBL_COLS[ety] != null { return v.fty == 'table' && v.sname == ety }
    if cgIsNestedElem(ety) {
        return v.fty == cgKeyFty(ety) && v.ety == cgKeyEty(ety)
    }
    return v.fty == ety
}

// Emitting an expression in an ELEMENT position, where the type is
// spelled as an element type rather than as an (fty, key) pair. A
// nested container has to be split back into the two, because a
// literal in that position needs to know both which container it is
// building and what its own elements are.
Val func cgExprExpectingElem(e:Node, ety:text) {
    if cgIsNestedElem(ety) {
        return cgExprExpecting(e, cgKeyFty(ety), cgKeyEty(ety))
    }
    // §8.9.4: a struct literal in an element position -- `arr[Person]
    // crowd = [{...}]`. Spelled as the (fty, key) pair a literal needs,
    // and ONLY for a literal: every other expression keeps reaching
    // cgExprExpecting with the element type in the fty slot, which is
    // what the non-literal paths below it already expect.
    if e != null && e.kind == 'MapLit' {
        if SF_NAMES[ety] != null { return cgExprExpecting(e, 'struct', ety) }
    }
    return cgExprExpecting(e, ety, '')
}

// Whether an element of this type holds a REFERENCE -- a struct or a
// nested container -- as opposed to a buffer (text) or nothing at all
// (a scalar). What separates them is which ownership question a store
// into the slot has to ask.
bool func cgElemIsRefcounted(ety:text) {
    if cgIsFuncElem(ety) { return false }
    if SF_NAMES[ety] != null { return true }
    if TBL_COLS[ety] != null { return true }
    if cgIsNestedElem(ety) { return true }
    // A handle element, on exactly the terms above: a store into one
    // of these slots is an alias and needs its own +1.
    return cgIsRefcounted(ety)
}

text func cgElemLty(ety:text) {
    if cgIsFuncElem(ety) { return 'ptr' }
    if SF_NAMES[ety] != null { return 'ptr' }
    if TBL_COLS[ety] != null { return 'ptr' }
    if cgIsNestedElem(ety) { return 'ptr' }
    return cgLtyOf(ety)
}

text func cgReleaseFnFor(fty:text, ety:text) {
    // `ety` carries the struct NAME for a struct, and the element type
    // for a container -- one slot, because a value is never both.
    // claude.md #176: a TAGGED struct always needs its own wrapper,
    // even owning nothing of its own -- its real allocation base sits
    // sixteen bytes back from the payload, not eight, so the generic
    // release would free the wrong address entirely.
    // claude.md #332: and so does a struct some weak field points at,
    // for the same shape of reason -- the wrapper is the only place
    // that knows this type's free is the moment every weak reference to
    // it has to start reading null. Without it the generic release
    // frees the value and nothing tells the weak blocks, which is
    // exactly the dangling read `weak` exists to prevent.
    if fty == 'struct' {
        if cgStructOwnsAnything(ety) || CG_TAGGED[ety] != null
                || SF_WEAK_TARGET[ety] != null {
            return cgReleaseStructFn(ety)
        }
    }
    // claude.md #265: the same per-table wrapper an arr[Table]'s own
    // cascade uses. It is a release rather than an unconditional free,
    // which is what makes it safe to reach from an ordinary ownership
    // site and not only from a container tearing its elements down.
    if fty == 'table' { return cgTableRowReleaseFn(ety) }
    if fty == 'enum' { return cgReleaseEnumFn(ety) }
    if fty == 'arr' && cgElemOwnsSomething(ety) { return cgReleaseArrayFn(ety) }
    if fty == 'map' && cgElemOwnsSomething(ety) { return cgReleaseMapFn(ety) }
    return cgReleaseFn(fty)
}

// The release of ONE element, given its type. A `text` is copied on
// alias and freed outright; a struct hands back its reference instead,
// through its own cascade -- the same shape with a different call.
text func cgElemReleaseFn(ety:text) {
    if cgIsNestedElem(ety) { return cgReleaseFnFor(cgKeyFty(ety), cgKeyEty(ety)) }
    if SF_NAMES[ety] != null { return cgReleaseFnFor('struct', ety) }
    if TBL_COLS[ety] != null { return cgTableRowReleaseFn(ety) }
    // A handle element gets its own destructor, never plain @free: a
    // blob owns its path and byte buffer, a regex its compiled
    // automaton, and neither is reachable from the pointer the slot
    // holds once that pointer is gone.
    if cgIsRefcounted(ety) { return cgReleaseFn(ety) }
    return '@free'
}

// A text operand beside an ascii one. Split out because the coercion
// has two completely different costs: a LITERAL is folded into an
// immortal .rodata constant with no call and no allocation, and
// anything else is a real validating conversion whose own temporary
// this expression then owns.
Val func cgTextToAscii(e:Node, v:Val) {
    if e != null {
        if e.kind == 'StringLit' {
            return cgVal(cgAsciiConst(rawText(e, 'value')), 'ptr', 'ascii')
        }
    }
    text out = cgTmp()
    cgOut(`  ${out} = call ptr @festina_ascii_from_text(ptr ${v.v})`)
    cgFreeTextTemp(e, v)
    Val made = cgVal(out, 'ptr', 'ascii')
    made.fresh = true
    return made
}

// claude.md #258: `s.charCodeAt(i)` on an ascii, emitted inline. There
// is no runtime function for it -- the one that used to exist was
// deleted, because this was its only caller and nothing about the
// operation needs a call.
//
// BRANCHLESS, deliberately: no new basic blocks, so the expression
// stays a straight-line value the surrounding emitter can keep treating
// as one, and so LLVM can hoist the loop-invariant length load without
// having to prove a guard. A null receiver is redirected to the empty
// literal -- whose one NUL byte makes even an empty ascii safe to load
// at 0 -- and the loaded byte is then discarded by the final select,
// which is also what answers null for an out-of-range index.
text func cgAsciiCharCodeAt(payload:text, idx:text) {
    text empty = cgAsciiConst('')
    text isNull = cgTmp()
    cgOut(`  ${isNull} = icmp eq ptr ${payload}, null`)
    text safeP = cgTmp()
    cgOut(`  ${safeP} = select i1 ${isNull}, ptr ${empty}, ptr ${payload}`)
    text lenP = cgTmp()
    cgOut(`  ${lenP} = getelementptr i8, ptr ${safeP}, i64 -16`)
    text len = cgTmp()
    cgOut(`  ${len} = load i64, ptr ${lenP}`)
    text low = cgTmp()
    cgOut(`  ${low} = icmp slt i64 ${idx}, 0`)
    text high = cgTmp()
    cgOut(`  ${high} = icmp sge i64 ${idx}, ${len}`)
    text oor = cgTmp()
    cgOut(`  ${oor} = or i1 ${low}, ${high}`)
    text safeI = cgTmp()
    cgOut(`  ${safeI} = select i1 ${oor}, i64 0, i64 ${idx}`)
    text byteP = cgTmp()
    cgOut(`  ${byteP} = getelementptr i8, ptr ${safeP}, i64 ${safeI}`)
    text byte = cgTmp()
    cgOut(`  ${byte} = load i8, ptr ${byteP}`)
    text code = cgTmp()
    cgOut(`  ${code} = zext i8 ${byte} to i64`)
    text out = cgTmp()
    cgOut(`  ${out} = select i1 ${oor}, i64 ${cgNullValue('int')}, i64 ${code}`)
    return out
}

// claude.md #130: `.splice(start, count, insertArr)` copies raw element
// BYTES out of a SEPARATE array's buffer -- a plain memcpy with no
// notion of a Festina type. Unlike push, whose single value has one
// source expression to ask about, there is no source expression here:
// the source is a whole array, read for its bytes, which goes on
// managing its own elements independently of what this array now does
// with the copies.
//
// So the newly-written range always takes its own reference,
// unconditionally and with no freshness check possible: a refcounted
// element is retained in place, a text one is REPLACED by a fresh copy
// (text has no shared representation to retain), and anything else
// needs nothing -- the bytes the runtime copied are already a complete
// independent value.
void func cgSpliceOwnRange(dataV:text, elemLty:text, ety:text, startV:text, countV:text) {
    if cgElemOwnsSomething(ety) == false { return }
    text idx = cgTmp()
    cgOut(`  ${idx} = alloca i64`)
    cgOut(`  store i64 0, ptr ${idx}`)
    text condL = cgLabel('spliceretain.loopcond')
    text bodyL = cgLabel('spliceretain.loopbody')
    text endL = cgLabel('spliceretain.loopend')
    cgOut(`  br label %${condL}`)
    cgBlockLabel(condL)
    text i = cgTmp()
    cgOut(`  ${i} = load i64, ptr ${idx}`)
    text go = cgTmp()
    cgOut(`  ${go} = icmp slt i64 ${i}, ${countV}`)
    cgOut(`  br i1 ${go}, label %${bodyL}, label %${endL}`)
    cgBlockLabel(bodyL)
    text abs = cgTmp()
    cgOut(`  ${abs} = add i64 ${startV}, ${i}`)
    text ep = cgTmp()
    cgOut(`  ${ep} = getelementptr ${elemLty}, ptr ${dataV}, i64 ${abs}`)
    text ev = cgTmp()
    cgOut(`  ${ev} = load ${elemLty}, ptr ${ep}`)
    if ety == 'text' {
        text owned = cgTmp()
        cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${ev})`)
        cgOut(`  store ptr ${owned}, ptr ${ep}`)
    } else {
        cgOut(`  call void @festina_retain(ptr ${ev})`)
    }
    text nx = cgTmp()
    cgOut(`  ${nx} = add i64 ${i}, 1`)
    cgOut(`  store i64 ${nx}, ptr ${idx}`)
    cgOut(`  br label %${condL}`)
    cgBlockLabel(endL)
}

// The counted loop both cascades share: the generated wrapper for a
// heap array about to be freed, and the scope exit of a
// frame-allocated one whose header is never freed but whose elements
// still hold something. It touches neither the data pointer nor the
// header -- the two callers need different things done with those.
void func cgReleaseArrayElements(dataV:text, lenV:text, elemFn:text, elemLty:text) {
    text idx = cgTmp()
    cgOut(`  ${idx} = alloca i64`)
    cgOut(`  store i64 0, ptr ${idx}`)
    text condL = cgLabel('relarr.loopcond')
    text bodyL = cgLabel('relarr.loopbody')
    text endL = cgLabel('relarr.loopend')
    cgOut(`  br label %${condL}`)
    cgBlockLabel(condL)
    text i = cgTmp()
    cgOut(`  ${i} = load i64, ptr ${idx}`)
    text go = cgTmp()
    cgOut(`  ${go} = icmp slt i64 ${i}, ${lenV}`)
    cgOut(`  br i1 ${go}, label %${bodyL}, label %${endL}`)
    cgBlockLabel(bodyL)
    text slot = cgTmp()
    cgOut(`  ${slot} = getelementptr ${elemLty}, ptr ${dataV}, i64 ${i}`)
    text v = cgTmp()
    cgOut(`  ${v} = load ${elemLty}, ptr ${slot}`)
    cgOut(`  call void ${elemFn}(ptr ${v})`)
    text nxt = cgTmp()
    cgOut(`  ${nxt} = add i64 ${i}, 1`)
    cgOut(`  store i64 ${nxt}, ptr ${idx}`)
    cgOut(`  br label %${condL}`)
    cgBlockLabel(endL)
}

// A generated function is built into a buffer of its own and pushed
// onto CG_FUNCS immediately, which puts it BEFORE the function whose
// body asked for it -- see cgFunc's own note. CG_BLOCK is saved and
// restored because the generated body has labels of its own and the
// interrupted body is still mid-block.
void func cgEmitGenerated(lines:arr[text]) {
    int i = 0
    while i < lines.length {
        CG_FUNCS.push(lines[i])
        i++
    }
}

// claude.md #80: the per-element-type cascade. It drops the refcount
// itself rather than calling festina_release_array, because the
// element loop has to run strictly BETWEEN the refcount check and the
// free -- the two cannot simply call each other.
// Whether this struct owns anything of its own -- a struct/arr/map
// field (refcounted) or a `text` one (an exclusively-owned buffer).
// Never transitive: a field's own cascade handles its own fields.
bool func cgStructOwnsAnything(sname:text) {
    if SF_NAMES[sname] == null { return false }
    if SF_NAMES[sname] == '' { return false }
    arr[text] names = SF_NAMES[sname].split('|')
    int i = 0
    while i < names.length {
        text f = SF_FTY[`${sname}.${names[i]}`]
        if f == 'text' { return true }
        if cgIsRefcounted(f) { return true }
        i++
    }
    return false
}

// The field walk both struct cascades share: the generated wrapper for
// a heap struct about to be freed, and the scope exit of a
// frame-allocated one whose own storage is never freed but whose
// fields still hold something. Touches neither the storage nor the
// header -- the callers need different things done with those.
void func cgReleaseStructFields(objPtr:text, sname:text) {
    arr[text] names = SF_NAMES[sname].split('|')
    int i = 0
    while i < names.length {
        text key = `${sname}.${names[i]}`
        text f = SF_FTY[key]
        bool managed = cgIsRefcounted(f)
        if f == 'text' { managed = true }
        // claude.md #332: a weak field owns its BLOCK and not the
        // object, so freeing this struct drops the indirection and
        // leaves the target's own lifetime exactly where it was. This
        // is the line that makes `weak` mean what it says.
        if SF_WEAK[key] != null { managed = false }
        if SF_WEAK[key] != null {
            text wfp = cgTmp()
            cgOut(`  ${wfp} = getelementptr %struct.${sname}, ptr ${objPtr}, i32 0, i32 ${SF_IDX[key]}`)
            text wfv = cgTmp()
            cgOut(`  ${wfv} = load ptr, ptr ${wfp}`)
            cgOut(`  call void @festina_weak_drop(ptr ${wfv})`)
        }
        if managed {
            // decisions.md #284: a text FIELD goes through
            // festina_free_z rather than plain free, and this is the
            // site that matters most for `clear` -- a struct holding a
            // secret holds it in a text field, and wiping only the
            // struct's own storage would leave it in the heap.
            //
            // Resolved BEFORE the field's own GEP temp, because
            // resolving it may GENERATE another cascade and that one's
            // temps come first. The same trap the array cascade has.
            text fn = '@festina_free_z'
            if f != 'text' { fn = cgReleaseFnFor(f, cgFieldEty(key)) }
            text fp = cgTmp()
            cgOut(`  ${fp} = getelementptr %struct.${sname}, ptr ${objPtr}, i32 0, i32 ${SF_IDX[key]}`)
            text fv = cgTmp()
            cgOut(`  ${fv} = load ptr, ptr ${fp}`)
            cgOut(`  call void ${fn}(ptr ${fv})`)
        }
        i++
    }
}

// The second half of a release key: a struct's NAME, or a container's
// element type. One slot, because a value is never both.
text func cgFieldEty(key:text) {
    if SF_SNAME[key] != null { return SF_SNAME[key] }
    if SF_ETY[key] != null { return SF_ETY[key] }
    return ''
}

text func cgRelKeyOf(name:text) {
    if cgFtyOf(name) == 'struct' { return cgSnameOf(name) }
    if cgFtyOf(name) == 'table' { return cgSnameOf(name) }
    // An enum too: its release can only be generated from the enum's
    // own name, and it rides in the same slot a struct's does.
    if cgFtyOf(name) == 'enum' { return cgSnameOf(name) }
    return cgEtyOf(name)
}

text func cgRelKeyVal(v:Val) {
    if v.fty == 'struct' { return v.sname }
    if v.fty == 'enum' { return v.sname }
    // A row too: the table name is the only thing its release can be
    // generated from, and it rides in the same slot a struct's does.
    if v.fty == 'table' { return v.sname }
    return v.ety
}

// ---------------------------------------------------------------------
// claude.md #120: cycle collection.
//
// A reference cycle never reaches zero, so refcounting alone never
// frees one. The answer is a synchronous TRIAL DELETION: when a
// release leaves a value still referenced, try it as a cycle root --
// markGray (tentatively remove every edge internal to the subgraph),
// scan (decide survival from the counts that remain), then black
// (restore a surviving region) or white (free the garbage).
//
// The whole thing is gated on whether the TYPE can reach itself. A
// program with no self-referencing type generates none of these
// functions and its releases run no trial, so it pays literally
// nothing for the collector existing.
//
// A type is identified here by a key that describes itself: a struct
// by its name, a container as `arr[T]`/`map[T]`. That is the same
// spelling festina/codegen.py uses, and it is what lets a child be
// handed around as one string instead of a pair.

// Spelled `arr:T` rather than `arr[T]`: Festina's `text` has no
// `.slice()`, so a key has to be decodable by `.split()`, and a struct
// name never contains a colon.
// The element type of a container, as the port spells one: a scalar's
// own name, a struct's name, or -- for a NESTED container -- the same
// `arr:T`/`map:T` key a release is cached under. One slot, three
// shapes, distinguished by whether it carries a colon.
text func cgEtyOfTy(t:Ty) {
    if t == null { return '' }
    if t.elem == null { return '' }
    if t.elem.kind == 'prim' { return t.elem.name }
    if t.elem.kind == 'struct' { return t.elem.name }
    // A table name is spelled exactly like a struct name here, and
    // TBL_COLS is what separates them everywhere it matters. Both are
    // bare, which is deliberate: the colon in `arr:T` is reserved for
    // telling a NESTED container from a named type, and a row is not
    // one.
    if t.elem.kind == 'table' { return t.elem.name }
    // claude.md #141: a function element, spelled with its whole
    // signature -- see cgIsFuncElem.
    if t.elem.kind == 'func' {
        text fsig = cgFuncSig(t.elem)
        if fsig == '' { return '' }
        return `func!${fsig}`
    }
    if t.elem.kind == 'arr' || t.elem.kind == 'map' {
        text inner = cgEtyOfTy(t.elem)
        if inner == '' { return '' }
        // Only one level deep: `arr[arr[arr[int]]]` would need a key
        // that nests, and nothing reaches for one. Refused rather than
        // mis-spelled.
        if cgIsNestedElem(inner) { return '' }
        return cgTypeKey(t.elem.kind, inner)
    }
    return ''
}

text func cgTypeKey(fty:text, ety:text) {
    if fty == 'struct' { return ety }
    if fty == 'arr' { return `arr:${ety}` }
    if fty == 'map' { return `map:${ety}` }
    return ''
}

text func cgKeyFty(key:text) {
    arr[text] parts = key.split(':')
    if parts.length == 2 { return parts[0] }
    return 'struct'
}

text func cgKeyEty(key:text) {
    arr[text] parts = key.split(':')
    if parts.length == 2 { return parts[1] }
    return key
}

// The type-graph edges a trial walks: a struct's struct/arr/map fields,
// a container's element type when it is one of those. Every leaf --
// text, blob, a scalar -- has no outgoing edge, because none of them
// holds a reference to another managed value.
arr[text] func cgManagedChildren(key:text) {
    arr[text] out = []
    if cgKeyFty(key) != 'struct' {
        text e = cgKeyEty(key)
        if SF_NAMES[e] != null { out.push(e) }
        return out
    }
    if SF_NAMES[key] == null { return out }
    if SF_NAMES[key] == '' { return out }
    arr[text] names = SF_NAMES[key].split('|')
    int i = 0
    while i < names.length {
        text fk = `${key}.${names[i]}`
        text f = SF_FTY[fk]
        // claude.md #332: a `weak` field is not an edge in this graph.
        // It holds its target without keeping it alive, so it can never
        // be the reference that keeps a cycle afloat -- which is the
        // only question this walk asks. Skipping it is what lets a
        // parent pointer stop making its own type cyclic, and with it
        // the detector, the traversals and the per-release trial all
        // disappear.
        if SF_WEAK[fk] == null {
            if f == 'struct' || f == 'arr' || f == 'map' {
                out.push(cgTypeKey(f, cgFieldEty(fk)))
            }
        }
        i++
    }
    return out
}

map[int] CG_CYCLIC = {}
map[text] CG_CYCLE_FNS = {}

// Whether values of this type can sit on a cycle -- whether the type
// can reach ITSELF through managed edges. Purely a property of the
// declared type graph, so it is computed once per key and cached.
bool func cgIsCyclic(key:text) {
    if key == '' { return false }
    if CG_CYCLIC[key] != null { return CG_CYCLIC[key] == 1 }
    map[int] seen = {}
    arr[text] frontier = cgManagedChildren(key)
    bool result = false
    while frontier.length > 0 {
        text child = frontier.pop()
        if child == key {
            result = true
            frontier = []
        } else if seen[child] == null {
            seen[child] = 1
            arr[text] more = cgManagedChildren(child)
            int j = 0
            while j < more.length {
                frontier.push(more[j])
                j++
            }
        }
    }
    if result { CG_CYCLIC[key] = 1 } else { CG_CYCLIC[key] = 0 }
    return result
}

// The four traversals, plus the two per-element helpers a container
// hands to festina_cycle_visit_*. Registered in the cache BEFORE the
// body is generated, exactly like the release wrappers -- which is the
// only thing standing between a self-referencing type and infinite
// generation.
text func cgCycleFn(op:text, key:text) {
    text ck = `${op}|${key}`
    if CG_CYCLE_FNS[ck] != null { return CG_CYCLE_FNS[ck] }
    text name = `@__festina_cycle_${op}_${cgUid()}`
    CG_CYCLE_FNS[ck] = name

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    if op == 'grayedge' {
        cgOut(`define void ${name}(ptr %c) {`)
        cgBlockLabel('entry')
        cgOut('  call void @festina_cycle_dec(ptr %c)')
        cgOut(`  call void ${cgCycleFn('gray', key)}(ptr %c)`)
        cgOut('  ret void')
        cgOut('}')
        cgOut('')
    } else if op == 'blackedge' {
        cgOut(`define void ${name}(ptr %c) {`)
        cgBlockLabel('entry')
        text recL = cgLabel('cyedge.rec')
        text doneL = cgLabel('cyedge.done')
        text nb = cgTmp()
        text cc = cgTmp()
        cgOut('  call void @festina_cycle_inc(ptr %c)')
        cgOut(`  ${nb} = call i8 @festina_cycle_needs_black(ptr %c)`)
        cgOut(`  ${cc} = icmp ne i8 ${nb}, 0`)
        cgOut(`  br i1 ${cc}, label %${recL}, label %${doneL}`)
        cgBlockLabel(recL)
        cgOut(`  call void ${cgCycleFn('black', key)}(ptr %c)`)
        cgOut(`  br label %${doneL}`)
        cgBlockLabel(doneL)
        cgOut('  ret void')
        cgOut('}')
        cgOut('')
    } else if cgKeyFty(key) == 'struct' {
        cgCycleStructBody(op, key, name)
    } else {
        cgCycleContainerBody(op, key, name)
    }
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

// The fields a trial traverses: exactly the cyclic-typed ones.
// Everything else the struct owns -- text buffers, acyclic containers
// -- is handled by `white`'s disposal instead, released through the
// ordinary machinery, because it provably is not part of any cycle and
// its counts were never touched by the trial.
arr[text] func cgCycleStructChildren(sname:text) {
    arr[text] out = []
    if SF_NAMES[sname] == null { return out }
    if SF_NAMES[sname] == '' { return out }
    arr[text] names = SF_NAMES[sname].split('|')
    int i = 0
    while i < names.length {
        text fk = `${sname}.${names[i]}`
        text f = SF_FTY[fk]
        // claude.md #332: skipped here too, and this is the half that
        // costs the time. Dropping it from cgManagedChildren alone only
        // changes whether the TYPE reads as cyclic -- a Node that still
        // reaches itself through `kids` keeps its detector, and a
        // traversal that still walked `parent` would still climb to the
        // root and back down the whole document on every release.
        if SF_WEAK[fk] == null {
            if f == 'struct' || f == 'arr' || f == 'map' {
                text ck = cgTypeKey(f, cgFieldEty(fk))
                if cgIsCyclic(ck) { out.push(`${SF_IDX[fk]}|${ck}`) }
            }
        }
        i++
    }
    return out
}

text func cgCycleLoadField(sname:text, idx:text) {
    text fp = cgTmp()
    cgOut(`  ${fp} = getelementptr %struct.${sname}, ptr %p, i32 0, i32 ${idx}`)
    text fv = cgTmp()
    cgOut(`  ${fv} = load ptr, ptr ${fp}`)
    return fv
}

void func cgCycleStructBody(op:text, sname:text, name:text) {
    arr[text] children = cgCycleStructChildren(sname)
    cgOut(`define void ${name}(ptr %p) {`)
    cgBlockLabel('entry')
    if op == 'gray' {
        text go = cgTmp()
        text cond = cgTmp()
        text walk = cgLabel('cygray.walk')
        text done = cgLabel('cygray.done')
        cgOut(`  ${go} = call i8 @festina_cycle_begin_gray(ptr %p)`)
        cgOut(`  ${cond} = icmp ne i8 ${go}, 0`)
        cgOut(`  br i1 ${cond}, label %${walk}, label %${done}`)
        cgBlockLabel(walk)
        int i = 0
        while i < children.length {
            arr[text] c = children[i].split('|')
            text fv = cgCycleLoadField(sname, c[0])
            cgOut(`  call void @festina_cycle_dec(ptr ${fv})`)
            cgOut(`  call void ${cgCycleFn('gray', c[1])}(ptr ${fv})`)
            i++
        }
        cgOut(`  br label %${done}`)
        cgBlockLabel(done)
    } else if op == 'scan' {
        text r = cgTmp()
        text is1 = cgTmp()
        text blackL = cgLabel('cyscan.black')
        text chk2 = cgLabel('cyscan.chk2')
        text walk = cgLabel('cyscan.walk')
        text done = cgLabel('cyscan.done')
        cgOut(`  ${r} = call i64 @festina_cycle_begin_scan(ptr %p)`)
        cgOut(`  ${is1} = icmp eq i64 ${r}, 1`)
        cgOut(`  br i1 ${is1}, label %${blackL}, label %${chk2}`)
        cgBlockLabel(blackL)
        cgOut(`  call void ${cgCycleFn('black', sname)}(ptr %p)`)
        cgOut(`  br label %${done}`)
        cgBlockLabel(chk2)
        text is2 = cgTmp()
        cgOut(`  ${is2} = icmp eq i64 ${r}, 2`)
        cgOut(`  br i1 ${is2}, label %${walk}, label %${done}`)
        cgBlockLabel(walk)
        int i2 = 0
        while i2 < children.length {
            arr[text] c = children[i2].split('|')
            text fv = cgCycleLoadField(sname, c[0])
            cgOut(`  call void ${cgCycleFn('scan', c[1])}(ptr ${fv})`)
            i2++
        }
        cgOut(`  br label %${done}`)
        cgBlockLabel(done)
    } else if op == 'black' {
        cgOut('  call void @festina_cycle_set_black(ptr %p)')
        int i3 = 0
        while i3 < children.length {
            arr[text] c = children[i3].split('|')
            text fv = cgCycleLoadField(sname, c[0])
            cgOut(`  call void @festina_cycle_inc(ptr ${fv})`)
            text nb = cgTmp()
            text cc = cgTmp()
            text rec = cgLabel('cyblack.rec')
            text nxt = cgLabel('cyblack.next')
            cgOut(`  ${nb} = call i8 @festina_cycle_needs_black(ptr ${fv})`)
            cgOut(`  ${cc} = icmp ne i8 ${nb}, 0`)
            cgOut(`  br i1 ${cc}, label %${rec}, label %${nxt}`)
            cgBlockLabel(rec)
            cgOut(`  call void ${cgCycleFn('black', c[1])}(ptr ${fv})`)
            cgOut(`  br label %${nxt}`)
            cgBlockLabel(nxt)
            i3++
        }
    } else {
        text go = cgTmp()
        text cond = cgTmp()
        text walk = cgLabel('cywhite.walk')
        text done = cgLabel('cywhite.done')
        cgOut(`  ${go} = call i8 @festina_cycle_begin_white(ptr %p)`)
        cgOut(`  ${cond} = icmp ne i8 ${go}, 0`)
        cgOut(`  br i1 ${cond}, label %${walk}, label %${done}`)
        cgBlockLabel(walk)
        int i4 = 0
        while i4 < children.length {
            arr[text] c = children[i4].split('|')
            text fv = cgCycleLoadField(sname, c[0])
            cgOut(`  call void ${cgCycleFn('white', c[1])}(ptr ${fv})`)
            i4++
        }
        // Dispose: everything the node owns that the trial did NOT
        // traverse -- ordinary releases, whose counts the trial never
        // altered. Cyclic children are NOT released here: markGray
        // already removed those counts and the white recursion above
        // frees whichever of them are garbage.
        arr[text] names = SF_NAMES[sname].split('|')
        int k = 0
        while k < names.length {
            text fk = `${sname}.${names[k]}`
            text f = SF_FTY[fk]
            bool cyclic = false
            if f == 'struct' || f == 'arr' || f == 'map' {
                if cgIsCyclic(cgTypeKey(f, cgFieldEty(fk))) { cyclic = true }
            }
            if cyclic == false {
                if cgIsRefcounted(f) {
                    text dfn = cgReleaseFnFor(f, cgFieldEty(fk))
                    text fv = cgCycleLoadField(sname, `${SF_IDX[fk]}`)
                    cgOut(`  call void ${dfn}(ptr ${fv})`)
                } else if f == 'text' {
                    text fv = cgCycleLoadField(sname, `${SF_IDX[fk]}`)
                    cgOut(`  call void @festina_free_z(ptr ${fv})`)
                }
            }
            k++
        }
        text hdr = cgTmp()
        cgOut(`  ${hdr} = getelementptr i8, ptr %p, i64 -8`)
        // claude.md #340: handed to the runtime's pending-free list
        // rather than freed here. A batch answers several roots, and a
        // node one root's sweep has finished with can still be REACHED
        // by a later root's sweep, through a field of some third node
        // that nothing nulls out -- so nothing in a batch is handed
        // back until every walk in it is done.
        cgOut(`  call void @festina_cycle_defer_free(ptr ${hdr})`)
        cgOut(`  br label %${done}`)
        cgBlockLabel(done)
    }
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
}

// An arr[T]/map[T] with a cyclic T: the same four operations, with the
// per-element loop delegated to the runtime's visit helper handing
// each element to the element type's own function -- or to a
// grayedge/blackedge helper where the edge has count work of its own.
// Disposal is the runtime's, covering the container's buffers and keys
// and never its elements.
void func cgCycleContainerBody(op:text, key:text, name:text) {
    bool isMap = cgKeyFty(key) == 'map'
    text elem = cgKeyEty(key)
    text visit = '@festina_cycle_visit_array'
    text dispose = '@festina_cycle_dispose_array'
    if isMap {
        visit = '@festina_cycle_visit_map'
        dispose = '@festina_cycle_dispose_map'
    }
    cgOut(`define void ${name}(ptr %p) {`)
    cgBlockLabel('entry')
    if op == 'gray' {
        text go = cgTmp()
        text cond = cgTmp()
        text walk = cgLabel('cygray.walk')
        text done = cgLabel('cygray.done')
        cgOut(`  ${go} = call i8 @festina_cycle_begin_gray(ptr %p)`)
        cgOut(`  ${cond} = icmp ne i8 ${go}, 0`)
        cgOut(`  br i1 ${cond}, label %${walk}, label %${done}`)
        cgBlockLabel(walk)
        cgOut(`  call void ${visit}(ptr %p, ptr ${cgCycleFn('grayedge', elem)})`)
        cgOut(`  br label %${done}`)
        cgBlockLabel(done)
    } else if op == 'scan' {
        text r = cgTmp()
        text is1 = cgTmp()
        text blackL = cgLabel('cyscan.black')
        text chk2 = cgLabel('cyscan.chk2')
        text walk = cgLabel('cyscan.walk')
        text done = cgLabel('cyscan.done')
        cgOut(`  ${r} = call i64 @festina_cycle_begin_scan(ptr %p)`)
        cgOut(`  ${is1} = icmp eq i64 ${r}, 1`)
        cgOut(`  br i1 ${is1}, label %${blackL}, label %${chk2}`)
        cgBlockLabel(blackL)
        cgOut(`  call void ${cgCycleFn('black', key)}(ptr %p)`)
        cgOut(`  br label %${done}`)
        cgBlockLabel(chk2)
        text is2 = cgTmp()
        cgOut(`  ${is2} = icmp eq i64 ${r}, 2`)
        cgOut(`  br i1 ${is2}, label %${walk}, label %${done}`)
        cgBlockLabel(walk)
        cgOut(`  call void ${visit}(ptr %p, ptr ${cgCycleFn('scan', elem)})`)
        cgOut(`  br label %${done}`)
        cgBlockLabel(done)
    } else if op == 'black' {
        cgOut('  call void @festina_cycle_set_black(ptr %p)')
        cgOut(`  call void ${visit}(ptr %p, ptr ${cgCycleFn('blackedge', elem)})`)
    } else {
        text go = cgTmp()
        text cond = cgTmp()
        text walk = cgLabel('cywhite.walk')
        text done = cgLabel('cywhite.done')
        cgOut(`  ${go} = call i8 @festina_cycle_begin_white(ptr %p)`)
        cgOut(`  ${cond} = icmp ne i8 ${go}, 0`)
        cgOut(`  br i1 ${cond}, label %${walk}, label %${done}`)
        cgBlockLabel(walk)
        cgOut(`  call void ${visit}(ptr %p, ptr ${cgCycleFn('white', elem)})`)
        cgOut(`  call void ${dispose}(ptr %p)`)
        cgOut(`  br label %${done}`)
        cgBlockLabel(done)
    }
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
}

// The still-referenced branch of a cyclic type's release wrapper: the
// value survives its own release, so record it as a possible cycle
// root. claude.md #120 ran the whole trial here, once per release;
// claude.md #340 hands the value and its three per-type traversal
// functions to the runtime's deferred-root buffer instead, and one
// collection answers a whole batch. No candidate check any more:
// festina_cycle_add_root makes the same null/immortal decision itself,
// and is also the only thing that can see whether this value is
// already waiting in the buffer.
void func cgCycleTrial(key:text, aliveL:text, doneL:text) {
    cgBlockLabel(aliveL)
    text g = cgCycleFn('gray', key)
    text sc = cgCycleFn('scan', key)
    text w = cgCycleFn('white', key)
    cgOut(`  call void @festina_cycle_add_root(ptr %payload, ptr ${g}, ptr ${sc}, ptr ${w})`)
    cgOut(`  br label %${doneL}`)
}

// claude.md #78: the per-struct cascade. Registered in the cache
// BEFORE the field walk, which is the only thing standing between a
// self-referential struct and infinite generation -- one that reaches
// itself finds its own name already there and gets it back. The
// wrapper may then call ITSELF, which is correct: the recursion it
// performs is at runtime over the real object graph, bounded by
// refcounts reaching zero.
// claude.md #85/#265: frees exactly one sqlite result row -- each of
// its own text columns, then the allocation itself.
//
// A row is deliberately not shaped like any other Festina value. The
// runtime builds it as a flat `col_count * 8` block with each text
// column strdup'd into its slot, and the refcount header sits one i64
// BEFORE the payload every offset is measured from -- so the base, not
// the payload, is what is freed. Nothing generic could be pointed at
// one, which is why this is a bespoke function rather than a case
// inside the ordinary release dispatch.
//
// Which columns hold a heap pointer is decided by the identical rule
// the runtime used when BUILDING the row, read off the same declared
// column types: `text` was strdup'd, everything else is a plain i64.
// free(NULL) is a no-op, which covers a column that was SQL NULL and
// so was never strdup'd at all.
text func cgTableRowReleaseFn(tname:text) {
    if CG_ROW_REL[tname] != null { return CG_ROW_REL[tname] }
    // claude.md #101/#109: a blob/img/aud column is a heap pointer too,
    // but not a plain buffer -- the runtime decoded the stored BLOB
    // into a real handle, and freeing it needs that type's own
    // destructor. An img owns a Cairo surface and an aud owns its
    // decoded PCM, neither of which @free releases; a blob owns its
    // path and byte buffer and carries a refcount besides. Each gets
    // its own call rather than the plain free a text column takes.
    arr[text] pre = TBL_TYPES[tname].split('|')
    int pi = 0
    while pi < TBL_NCOLS[tname] {
        if cgLtyOf(pre[pi]) == '' {
            cgUnported(`table column of type ${pre[pi]}`)
            return ''
        }
        pi++
    }
    text name = `@__festina_release_row_${tname}_${cgUid()}`
    CG_ROW_REL[tname] = name

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${name}(ptr %row) {`)
    cgBlockLabel('entry')
    // Null first: a row-typed binding reads null until it is assigned,
    // and `free` nulls its slot again afterwards.
    text nullL = cgLabel('relrow.null')
    text checkL = cgLabel('relrow.check')
    text freeL = cgLabel('relrow.free')
    text isNull = cgTmp()
    cgOut(`  ${isNull} = icmp eq ptr %row, null`)
    cgOut(`  br i1 ${isNull}, label %${nullL}, label %${checkL}`)
    cgBlockLabel(checkL)
    text chk = cgTmp()
    cgOut(`  ${chk} = call i8 @festina_release_check(ptr %row)`)
    text cond = cgTmp()
    cgOut(`  ${cond} = icmp ne i8 ${chk}, 0`)
    cgOut(`  br i1 ${cond}, label %${freeL}, label %${nullL}`)
    cgBlockLabel(freeL)
    arr[text] ctypes = TBL_TYPES[tname].split('|')
    int n = TBL_NCOLS[tname]
    int i = 0
    while i < n {
        text colFree = ''
        if ctypes[i] == 'text' { colFree = '@free' }
        if ctypes[i] == 'blob' { colFree = '@festina_blob_release' }
        if ctypes[i] == 'img' { colFree = '@festina_image_free' }
        if ctypes[i] == 'aud' { colFree = '@festina_audio_free' }
        if colFree != '' {
            text slot = cgTmp()
            cgOut(`  ${slot} = getelementptr i64, ptr %row, i64 ${i}`)
            text v = cgTmp()
            cgOut(`  ${v} = load ptr, ptr ${slot}`)
            cgOut(`  call void ${colFree}(ptr ${v})`)
        }
        i++
    }
    text base = cgTmp()
    cgOut(`  ${base} = getelementptr i8, ptr %row, i64 -8`)
    cgOut(`  call void @free(ptr ${base})`)
    cgOut(`  br label %${nullL}`)
    cgBlockLabel(nullL)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

text func cgReleaseStructFn(sname:text) {
    if CG_STRUCT_REL[sname] != null { return CG_STRUCT_REL[sname] }
    text name = `@__festina_release_struct_${sname}`
    CG_STRUCT_REL[sname] = name

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${name}(ptr %payload) {`)
    cgBlockLabel('entry')
    text chk = cgTmp()
    cgOut(`  ${chk} = call i8 @festina_release_check(ptr %payload)`)
    text cond = cgTmp()
    cgOut(`  ${cond} = icmp ne i8 ${chk}, 0`)
    text freeL = cgLabel('relstruct.free')
    text doneL = cgLabel('relstruct.done')
    // claude.md #120: a type that can sit on a cycle takes a third
    // branch -- the not-last-reference case runs a trial deletion
    // instead of doing nothing, because this release may be the last
    // EXTERNAL reference to a cycle whose internal edges hold every
    // count above zero. An acyclic type keeps the plain two-way branch
    // and pays nothing.
    bool cyclic = cgIsCyclic(sname)
    text aliveL = doneL
    if cyclic { aliveL = cgLabel('relstruct.alive') }
    cgOut(`  br i1 ${cond}, label %${freeL}, label %${aliveL}`)
    cgBlockLabel(freeL)
    cgReleaseStructFields('%payload', sname)
    text hdr = cgTmp()
    // claude.md #176: sixteen back for a tagged struct -- tag word,
    // then refcount word, then payload.
    text hdrOff = '-8'
    if CG_TAGGED[sname] != null { hdrOff = '-16' }
    // claude.md #332: every weak reference aimed here reads null from
    // now on. Emitted only for a type some weak field actually targets,
    // so no other program pays for it.
    if SF_WEAK_TARGET[sname] != null {
        cgOut('  call void @festina_weak_died(ptr %payload)')
    }
    cgOut(`  ${hdr} = getelementptr i8, ptr %payload, i64 ${hdrOff}`)
    cgOut(`  call void @festina_free_z(ptr ${hdr})`)
    cgOut(`  br label %${doneL}`)
    if cyclic { cgCycleTrial(sname, aliveL, doneL) }
    cgBlockLabel(doneL)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

// claude.md #80: the map counterpart of the array cascade, and it
// needs one more piece. A map's ENTRIES are opaque to codegen in a way
// an array's flat buffer is not -- the entry layout lives in the
// runtime -- so the per-value release cannot be a loop emitted here.
// It goes through festina_map_for_each instead, which takes a callback
// of a fixed shape, so a small TRAMPOLINE is generated to discard the
// key and reinterpret the raw i64 value.
//
// The trampoline is never cached the way the wrappers are: it is
// needed exactly once, at the one site that generates it.
// claude.md #184: the bridge between festina_array_sort's comparator
// ABI -- `int(*)(const void*, const void*, void*)`, given a real
// userdata slot from the start so this never needs a global -- and a
// Festina `func[T,T]:int`. Cached per element type, because decoding
// the two raw slots needs THIS type's own LLVM type and the indirect
// call's argument types have to match the comparator exactly.
text func cgSortTrampoline(ety:text) {
    if CG_SORT_TRAMP[ety] != null { return CG_SORT_TRAMP[ety] }
    text name = `@__festina_sortcmp_${cgUid()}`
    CG_SORT_TRAMP[ety] = name
    text elemLty = cgElemLty(ety)

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define i32 ${name}(ptr %a, ptr %b, ptr %userdata) {`)
    cgBlockLabel('entry')
    text av = cgTmp()
    cgOut(`  ${av} = load ${elemLty}, ptr %a`)
    text bv = cgTmp()
    cgOut(`  ${bv} = load ${elemLty}, ptr %b`)
    text r = cgTmp()
    cgOut(`  ${r} = call i64 %userdata(${elemLty} ${av}, ${elemLty} ${bv})`)
    text r32 = cgTmp()
    cgOut(`  ${r32} = trunc i64 ${r} to i32`)
    cgOut(`  ret i32 ${r32}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

// The same bridge for `map.forEach`: the runtime hands back a raw i64
// and the key, and only the compiler knows what the i64 means. Never
// cached -- the callback is part of the body, so two forEach calls
// with different callbacks need two trampolines.
text func cgMapForEachTrampoline(vty:text, cbName:text) {
    text name = `@__festina_maptrampoline_${cgUid()}`
    text vlty = cgElemLty(vty)

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${name}(i64 %raw, ptr %key) {`)
    cgBlockLabel('entry')
    text v = cgMapFromI64('%raw', vlty)
    cgOut(`  call void ${cbName}(${vlty} ${v}, ptr %key)`)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

// ---------------------------------------------------------------------
// claude.md #159/#173/#233: parsing JSON into a declared type.
//
// `text.toStruct(T)` and `text.toArr(T)` generate a builder per target
// type, cached, that walks a cursor the runtime owns. Every read
// either returns a valid value or throws from inside the runtime and
// never returns, so nothing generated here branches on failure.
//
// What the generated code DOES have to handle is a throw from
// somewhere deeper: a half-built value is on this frame and nothing
// else owns it yet. Each builder registers what it holds on the
// runtime's cleanup stack -- the header it is filling in, and each
// key text between its read and its free -- so festina_throw releases
// them on the way to the catching try. Nested builders push and pop
// above their caller's entries, which is what makes the release order
// right: an inner half-built value goes before the outer one it would
// have been stored into.
//
// This is deliberately NOT the sjlj-per-builder design an earlier
// round used: that made any program using .toStruct() a "uses try"
// program, which has no lowering at all on wasm32 or AArch64.

// The builder for one target type, generated on first use and cached.
// The key is the type spelling, so `arr[int]` and a struct named `int`
// could never collide -- they are `arr:int` and `int`.
text func cgFromJsonFn(key:text) {
    if CG_FROMJSON[key] != null { return CG_FROMJSON[key] }
    if cgKeyFty(key) == 'arr' { return cgFromJsonArrFn(cgKeyEty(key)) }
    if cgKeyFty(key) == 'map' { return cgFromJsonMapFn(cgKeyEty(key)) }
    return cgFromJsonStructFn(key)
}

// Reading ONE value at the cursor. A scalar is a single runtime call;
// a nested struct or container recurses into its own builder, exactly
// as JSON rendering recurses.
text func cgJsonReadValue(fty:text, key:text) {
    if fty == 'struct' || fty == 'arr' || fty == 'map' {
        text fn = cgFromJsonFn(cgTypeKey(fty, key))
        text v = cgTmp()
        cgOut(`  ${v} = call ptr ${fn}(ptr %cursor)`)
        return v
    }
    text v2 = cgTmp()
    if fty == 'int' { cgOut(`  ${v2} = call i64 @festina_json_read_int(ptr %cursor)`) }
    else if fty == 'float' { cgOut(`  ${v2} = call double @festina_json_read_float(ptr %cursor)`) }
    else if fty == 'bool' { cgOut(`  ${v2} = call i8 @festina_json_read_bool(ptr %cursor)`) }
    else { cgOut(`  ${v2} = call ptr @festina_json_read_text(ptr %cursor)`) }
    return v2
}

text func cgFromJsonStructFn(sname:text) {
    text key = sname
    if CG_FROMJSON[key] != null { return CG_FROMJSON[key] }
    text name = `@__festina_from_json_struct_${cgUid()}`
    CG_FROMJSON[key] = name

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define ptr ${name}(ptr %cursor) {`)
    cgBlockLabel('entry')
    text out = cgFreshHeaderTagged(`%struct.${sname}`, cgStructTag(sname))
    cgOut(`  call void @festina_cleanup_push(ptr ${out}, ptr ${cgReleaseFnFor('struct', sname)})`)
    cgOut('  call void @festina_json_object_start(ptr %cursor)')
    text first = cgTmp()
    cgOut(`  ${first} = alloca i8`)
    cgOut(`  store i8 1, ptr ${first}`)
    text loopL = cgLabel('fromjson.loop')
    text endL = cgLabel('fromjson.end')
    text readkeyL = cgLabel('fromjson.readkey')
    text keydoneL = cgLabel('fromjson.keydone')
    cgOut(`  br label %${loopL}`)
    cgBlockLabel(loopL)
    text done = cgTmp()
    cgOut(`  ${done} = call i8 @festina_json_object_next(ptr %cursor, ptr ${first})`)
    text doneB = cgTmp()
    cgOut(`  ${doneB} = icmp ne i8 ${done}, 0`)
    cgOut(`  br i1 ${doneB}, label %${endL}, label %${readkeyL}`)
    cgBlockLabel(readkeyL)
    text keyReg = cgTmp()
    cgOut(`  ${keyReg} = call ptr @festina_json_read_key(ptr %cursor)`)
    cgOut(`  call void @festina_cleanup_push(ptr ${keyReg}, ptr @free)`)

    arr[text] names = SF_NAMES[sname].split('|')
    int i = 0
    while i < names.length {
        text fk = `${sname}.${names[i]}`
        text matchL = cgLabel(`fromjson.match${i}`)
        text nextL = cgLabel(`fromjson.check${i}`)
        text matches = cgTmp()
        cgOut(`  ${matches} = call i8 @festina_json_key_matches(ptr ${keyReg}, ptr ${cgStringConst(names[i])})`)
        text matchesB = cgTmp()
        cgOut(`  ${matchesB} = icmp ne i8 ${matches}, 0`)
        cgOut(`  br i1 ${matchesB}, label %${matchL}, label %${nextL}`)
        cgBlockLabel(matchL)
        text slot = cgTmp()
        cgOut(`  ${slot} = getelementptr %struct.${sname}, ptr ${out}, i32 0, i32 ${SF_IDX[fk]}`)
        text ffty = SF_FTY[fk]
        text fkey = ''
        if ffty == 'struct' { fkey = SF_SNAME[fk] }
        if ffty == 'arr' || ffty == 'map' { fkey = SF_ETY[fk] }
        text oldVal = ''
        if ffty == 'text' || cgIsRefcounted(ffty) {
            oldVal = cgTmp()
            cgOut(`  ${oldVal} = load ptr, ptr ${slot}`)
        }
        text v = cgJsonReadValue(ffty, fkey)
        cgOut(`  store ${SF_LTY[fk]} ${v}, ptr ${slot}`)
        // A duplicate key overwrites, last one wins -- which means
        // whatever the earlier one stored has to be given back, the
        // same convention a map literal's own repeated key follows.
        if oldVal != '' {
            if ffty == 'text' {
                cgOut(`  call void @free(ptr ${oldVal})`)
            } else {
                cgOut(`  call void ${cgReleaseFnFor(ffty, fkey)}(ptr ${oldVal})`)
            }
        }
        cgOut(`  br label %${keydoneL}`)
        cgBlockLabel(nextL)
        i++
    }
    // An unrecognized key's value is skipped rather than refused:
    // lenient, forward-compatible parsing.
    cgOut('  call void @festina_json_skip_field_value(ptr %cursor)')
    cgOut(`  br label %${keydoneL}`)
    cgBlockLabel(keydoneL)
    cgOut('  call void @festina_cleanup_pop()')
    cgOut(`  call void @free(ptr ${keyReg})`)
    cgOut(`  br label %${loopL}`)
    cgBlockLabel(endL)
    cgOut('  call void @festina_cleanup_pop()')
    cgOut(`  ret ptr ${out}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

// claude.md #173: the map[T] counterpart. Unlike the struct builder's
// own loop -- which matches each key against a FIXED set of field
// names and skips anything else -- every key here becomes an entry.
// That is the whole difference: arbitrary keys are what a map target
// is for.
// ---------------------------------------------------------------------
// claude.md #114/#190: rendering a value as JSON.
//
// One generated walker per type, cached, registered BEFORE its body is
// generated so a self-referencing struct produces ONE function that
// calls itself rather than recursing forever at compile time -- the
// same load-bearing cache write the release wrappers use.
//
// The recursion is depth-capped at 32 and a value past the cap renders
// as null. A cyclic value is constructible, and a DEBUG rendering that
// crashed the program it is debugging would be worse than an honest
// truncation.

// A compile-time-known string, appended with its length rather than
// through a runtime strlen the compiler already knows the answer to.
// A literal double quote. Festina's single-quoted strings take `\'`
// for their own delimiter, so a bare `"` is ordinary -- but a template
// literal is the only place this is ever interpolated, and spelling it
// once keeps the JSON key construction below readable.
text func cgDq() {
    return 34.toChar()
}

void func cgSbConst(sb:text, lit:text) {
    cgOut(`  call void @festina_sb_append_n(ptr ${sb}, ptr ${cgStringConst(lit)}, i64 ${cgUtf8Bytes(lit)})`)
}

// ONE value, at a slot, of a given type -- the shared field, element
// and entry emitter every generated walker is built from.
void func cgJsonSlot(sb:text, fty:text, key:text, slot:text, depth:text) {
    text v = cgTmp()
    if fty == 'int' {
        cgOut(`  ${v} = load i64, ptr ${slot}`)
        cgOut(`  call void @festina_sb_append_json_int(ptr ${sb}, i64 ${v})`)
        return
    }
    if fty == 'float' {
        cgOut(`  ${v} = load double, ptr ${slot}`)
        cgOut(`  call void @festina_sb_append_json_float(ptr ${sb}, double ${v})`)
        return
    }
    if fty == 'bool' {
        cgOut(`  ${v} = load i8, ptr ${slot}`)
        cgOut(`  call void @festina_sb_append_json_bool(ptr ${sb}, i8 ${v})`)
        return
    }
    if fty == 'text' {
        cgOut(`  ${v} = load ptr, ptr ${slot}`)
        cgOut(`  call void @festina_sb_append_json_text(ptr ${sb}, ptr ${v})`)
        return
    }
    if fty == 'struct' || fty == 'table' || fty == 'arr' || fty == 'map' {
        cgOut(`  ${v} = load ptr, ptr ${slot}`)
        text ik = key
        if fty == 'arr' || fty == 'map' { ik = cgTypeKey(fty, key) }
        text inner = cgJsonFn(ik)
        text d = cgTmp()
        cgOut(`  ${d} = add i64 ${depth}, 1`)
        cgOut(`  call void ${inner}(ptr ${v}, ptr ${sb}, i64 ${d})`)
        return
    }
    // Anything with no text form of its own renders as a labelled
    // handle rather than as nothing.
    cgOut(`  ${v} = load ptr, ptr ${slot}`)
    text q = cgDq()
    text label = cgStringConst(`${q}<${fty}>${q}`)
    cgOut(`  call void @festina_sb_append_handle(ptr ${sb}, ptr ${v}, ptr ${label})`)
}

text func cgJsonFn(key:text) {
    if CG_JSON[key] != null { return CG_JSON[key] }
    text name = `@__festina_json_${cgUid()}`
    CG_JSON[key] = name
    text kf = cgKeyFty(key)
    text ke = cgKeyEty(key)

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${name}(ptr %v, ptr %sb, i64 %depth) {`)
    cgBlockLabel('entry')
    text nullL = cgLabel('json.null')
    text deepL = cgLabel('json.deep')
    text goL = cgLabel('json.go')
    text isnull = cgTmp()
    cgOut(`  ${isnull} = icmp eq ptr %v, null`)
    cgOut(`  br i1 ${isnull}, label %${nullL}, label %${deepL}`)
    cgBlockLabel(nullL)
    cgSbConst('%sb', 'null')
    cgOut('  ret void')
    cgBlockLabel(deepL)
    text toodeep = cgTmp()
    cgOut(`  ${toodeep} = icmp sgt i64 %depth, 32`)
    cgOut(`  br i1 ${toodeep}, label %${nullL}, label %${goL}`)
    cgBlockLabel(goL)

    // claude.md #111: a row is flat 8-byte cells with a presence mask
    // one slot past the last column, and an UNDEFINED column is
    // OMITTED -- exactly what JSON.stringify does with an undefined
    // property, which is the analogy #111 was built on. That omission
    // is why a row cannot borrow the struct branch's comma placement:
    // which column comes first is not known until run time, so the
    // separator has to be decided from a flag the loop carries rather
    // than from the index.
    if TBL_COLS[ke] != null {
        arr[text] cnames = TBL_COLS[ke].split('|')
        arr[text] ctypes = TBL_TYPES[ke].split('|')
        int ncols = TBL_NCOLS[ke]
        text firstSlot = cgTmp()
        cgOut(`  ${firstSlot} = alloca i8`)
        cgOut(`  store i8 1, ptr ${firstSlot}`)
        cgSbConst('%sb', '{')
        text maskP = cgTmp()
        cgOut(`  ${maskP} = getelementptr i8, ptr %v, i64 ${ncols * 8}`)
        text mask = cgTmp()
        cgOut(`  ${mask} = load i64, ptr ${maskP}`)
        int ci = 0
        while ci < ncols {
            text skipL = cgLabel(`json.skip${ci}`)
            text emitL = cgLabel(`json.emit${ci}`)
            text csepL = cgLabel(`json.sep${ci}`)
            text ckeyL = cgLabel(`json.key${ci}`)
            // The mask holds one bit per column and an int is 64 bits
            // wide, so a table past its sixty-fourth column has no bit
            // to test and its columns are always rendered.
            if ci < 64 {
                text bit = cgTmp()
                cgOut(`  ${bit} = and i64 ${mask}, ${1 << ci}`)
                text present = cgTmp()
                cgOut(`  ${present} = icmp ne i64 ${bit}, 0`)
                cgOut(`  br i1 ${present}, label %${emitL}, label %${skipL}`)
            } else {
                cgOut(`  br label %${emitL}`)
            }
            cgBlockLabel(emitL)
            text fst = cgTmp()
            cgOut(`  ${fst} = load i8, ptr ${firstSlot}`)
            text isFirst = cgTmp()
            cgOut(`  ${isFirst} = icmp ne i8 ${fst}, 0`)
            cgOut(`  br i1 ${isFirst}, label %${ckeyL}, label %${csepL}`)
            cgBlockLabel(csepL)
            cgSbConst('%sb', ',')
            cgOut(`  br label %${ckeyL}`)
            cgBlockLabel(ckeyL)
            cgOut(`  store i8 0, ptr ${firstSlot}`)
            cgSbConst('%sb', `${cgDq()}${cnames[ci]}${cgDq()}:`)
            text slot = cgTmp()
            cgOut(`  ${slot} = getelementptr i8, ptr %v, i64 ${ci * 8}`)
            if ctypes[ci] == 'bool' {
                // A column stores a bool in a full i64 cell carrying
                // the INT null sentinel -- not the i8-with-2 form a
                // struct field uses, so it needs its own appender.
                text bv = cgTmp()
                cgOut(`  ${bv} = load i64, ptr ${slot}`)
                cgOut(`  call void @festina_sb_append_json_bool64(ptr %sb, i64 ${bv})`)
            } else {
                cgJsonSlot('%sb', ctypes[ci], '', slot, '%depth')
            }
            cgOut(`  br label %${skipL}`)
            cgBlockLabel(skipL)
            ci++
        }
        cgSbConst('%sb', '}')
    } else if kf == 'struct' {
        arr[text] fnames = []
        if SF_NAMES[ke] != '' { fnames = SF_NAMES[ke].split('|') }
        int i = 0
        while i < fnames.length {
            text prefix = ',"'
            if i == 0 { prefix = '{"' }
            cgSbConst('%sb', `${prefix}${fnames[i]}${cgDq()}:`)
            text fk = `${ke}.${fnames[i]}`
            text fp = cgTmp()
            cgOut(`  ${fp} = getelementptr %struct.${ke}, ptr %v, i32 0, i32 ${SF_IDX[fk]}`)
            text ffty = SF_FTY[fk]
            text fkey = ''
            if ffty == 'struct' { fkey = SF_SNAME[fk] }
            if ffty == 'arr' || ffty == 'map' { fkey = SF_ETY[fk] }
            cgJsonSlot('%sb', ffty, fkey, fp, '%depth')
            i++
        }
        if fnames.length == 0 { cgSbConst('%sb', '{') }
        cgSbConst('%sb', '}')
    } else if kf == 'arr' {
        text elemLty = cgElemLty(ke)
        text esize = '8'
        if ke == 'bool' { esize = '1' }
        cgSbConst('%sb', '[')
        text lenP = cgTmp()
        cgOut(`  ${lenP} = getelementptr %struct._FestinaArray, ptr %v, i32 0, i32 0`)
        text n = cgTmp()
        cgOut(`  ${n} = load i64, ptr ${lenP}`)
        text dataP = cgTmp()
        cgOut(`  ${dataP} = getelementptr %struct._FestinaArray, ptr %v, i32 0, i32 1`)
        text dataV = cgTmp()
        cgOut(`  ${dataV} = load ptr, ptr ${dataP}`)
        text iSlot = cgTmp()
        cgOut(`  ${iSlot} = alloca i64`)
        cgOut(`  store i64 0, ptr ${iSlot}`)
        text condL = cgLabel('json.acond')
        text loopL = cgLabel('json.abody')
        text sepL = cgLabel('json.asep')
        text elemL = cgLabel('json.aelem')
        text doneL = cgLabel('json.adone')
        cgOut(`  br label %${condL}`)
        cgBlockLabel(condL)
        text iv = cgTmp()
        cgOut(`  ${iv} = load i64, ptr ${iSlot}`)
        text more = cgTmp()
        cgOut(`  ${more} = icmp slt i64 ${iv}, ${n}`)
        cgOut(`  br i1 ${more}, label %${loopL}, label %${doneL}`)
        cgBlockLabel(loopL)
        text nonfirst = cgTmp()
        cgOut(`  ${nonfirst} = icmp sgt i64 ${iv}, 0`)
        cgOut(`  br i1 ${nonfirst}, label %${sepL}, label %${elemL}`)
        cgBlockLabel(sepL)
        cgSbConst('%sb', ',')
        cgOut(`  br label %${elemL}`)
        cgBlockLabel(elemL)
        text off = cgTmp()
        cgOut(`  ${off} = mul i64 ${iv}, ${esize}`)
        text ep = cgTmp()
        cgOut(`  ${ep} = getelementptr i8, ptr ${dataV}, i64 ${off}`)
        text efty = ke
        text ekey = ''
        if SF_NAMES[ke] != null { efty = 'struct'  ekey = ke }
        else if TBL_COLS[ke] != null { efty = 'table'  ekey = ke }
        else if cgIsNestedElem(ke) { efty = cgKeyFty(ke)  ekey = cgKeyEty(ke) }
        cgJsonSlot('%sb', efty, ekey, ep, '%depth')
        text nx = cgTmp()
        cgOut(`  ${nx} = add i64 ${iv}, 1`)
        cgOut(`  store i64 ${nx}, ptr ${iSlot}`)
        cgOut(`  br label %${condL}`)
        cgBlockLabel(doneL)
        cgSbConst('%sb', ']')
    } else {
        // A map walks its BUCKETS by capacity rather than a dense
        // range, so a tombstone and an empty slot both have to be
        // recognized and skipped -- and whether a comma is owed cannot
        // be read off the index the way an array's can, because the
        // live entries are not contiguous.
        text capP = cgTmp()
        cgOut(`  ${capP} = getelementptr %struct._FestinaMap, ptr %v, i32 0, i32 2`)
        text cap = cgTmp()
        cgOut(`  ${cap} = load i64, ptr ${capP}`)
        text entP = cgTmp()
        cgOut(`  ${entP} = getelementptr %struct._FestinaMap, ptr %v, i32 0, i32 1`)
        text ents = cgTmp()
        cgOut(`  ${ents} = load ptr, ptr ${entP}`)
        cgSbConst('%sb', '{')
        text iSlot = cgTmp()
        cgOut(`  ${iSlot} = alloca i64`)
        cgOut(`  store i64 0, ptr ${iSlot}`)
        text emittedSlot = cgTmp()
        cgOut(`  ${emittedSlot} = alloca i8`)
        cgOut(`  store i8 0, ptr ${emittedSlot}`)
        text condL = cgLabel('json.mcond')
        text loopL = cgLabel('json.mbody')
        text liveL = cgLabel('json.mlive')
        text sepL = cgLabel('json.msep')
        text kvL = cgLabel('json.mkv')
        text nextL = cgLabel('json.mnext')
        text doneL = cgLabel('json.mdone')
        cgOut(`  br label %${condL}`)
        cgBlockLabel(condL)
        text iv = cgTmp()
        cgOut(`  ${iv} = load i64, ptr ${iSlot}`)
        text more = cgTmp()
        cgOut(`  ${more} = icmp slt i64 ${iv}, ${cap}`)
        cgOut(`  br i1 ${more}, label %${loopL}, label %${doneL}`)
        cgBlockLabel(loopL)
        text off = cgTmp()
        cgOut(`  ${off} = mul i64 ${iv}, 16`)
        text entp = cgTmp()
        cgOut(`  ${entp} = getelementptr i8, ptr ${ents}, i64 ${off}`)
        text keyv = cgTmp()
        cgOut(`  ${keyv} = load ptr, ptr ${entp}`)
        text isNull2 = cgTmp()
        cgOut(`  ${isNull2} = icmp eq ptr ${keyv}, null`)
        text isTomb = cgTmp()
        cgOut(`  ${isTomb} = icmp eq ptr ${keyv}, inttoptr (i64 1 to ptr)`)
        text skip = cgTmp()
        cgOut(`  ${skip} = or i1 ${isNull2}, ${isTomb}`)
        cgOut(`  br i1 ${skip}, label %${nextL}, label %${liveL}`)
        cgBlockLabel(liveL)
        text emitted = cgTmp()
        cgOut(`  ${emitted} = load i8, ptr ${emittedSlot}`)
        text nonfirst = cgTmp()
        cgOut(`  ${nonfirst} = icmp ne i8 ${emitted}, 0`)
        cgOut(`  br i1 ${nonfirst}, label %${sepL}, label %${kvL}`)
        cgBlockLabel(sepL)
        cgSbConst('%sb', ',')
        cgOut(`  br label %${kvL}`)
        cgBlockLabel(kvL)
        cgOut(`  call void @festina_sb_append_json_text(ptr %sb, ptr ${keyv})`)
        cgSbConst('%sb', ':')
        text vslot = cgTmp()
        cgOut(`  ${vslot} = getelementptr i8, ptr ${entp}, i64 8`)
        text vfty = ke
        text vkey = ''
        if SF_NAMES[ke] != null { vfty = 'struct'  vkey = ke }
        else if TBL_COLS[ke] != null { vfty = 'table'  vkey = ke }
        else if cgIsNestedElem(ke) { vfty = cgKeyFty(ke)  vkey = cgKeyEty(ke) }
        cgJsonSlot('%sb', vfty, vkey, vslot, '%depth')
        cgOut(`  store i8 1, ptr ${emittedSlot}`)
        cgOut(`  br label %${nextL}`)
        cgBlockLabel(nextL)
        text nx = cgTmp()
        cgOut(`  ${nx} = add i64 ${iv}, 1`)
        cgOut(`  store i64 ${nx}, ptr ${iSlot}`)
        cgOut(`  br label %${condL}`)
        cgBlockLabel(doneL)
        cgSbConst('%sb', '}')
    }
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

text func cgFromJsonMapFn(vty:text) {
    text key = `map:${vty}`
    if CG_FROMJSON[key] != null { return CG_FROMJSON[key] }
    text name = `@__festina_from_json_map_${cgUid()}`
    CG_FROMJSON[key] = name

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define ptr ${name}(ptr %cursor) {`)
    cgBlockLabel('entry')
    text out = cgFreshHeader('%struct._FestinaMap')
    cgOut(`  call void @festina_cleanup_push(ptr ${out}, ptr ${cgReleaseFnFor('map', vty)})`)
    cgOut('  call void @festina_json_object_start(ptr %cursor)')
    text first = cgTmp()
    cgOut(`  ${first} = alloca i8`)
    cgOut(`  store i8 1, ptr ${first}`)
    text loopL = cgLabel('fromjson.mloop')
    text endL = cgLabel('fromjson.mend')
    text entryL = cgLabel('fromjson.mentry')
    cgOut(`  br label %${loopL}`)
    cgBlockLabel(loopL)
    text done = cgTmp()
    cgOut(`  ${done} = call i8 @festina_json_object_next(ptr %cursor, ptr ${first})`)
    text doneB = cgTmp()
    cgOut(`  ${doneB} = icmp ne i8 ${done}, 0`)
    cgOut(`  br i1 ${doneB}, label %${endL}, label %${entryL}`)
    cgBlockLabel(entryL)
    text keyReg = cgTmp()
    cgOut(`  ${keyReg} = call ptr @festina_json_read_key(ptr %cursor)`)
    cgOut(`  call void @festina_cleanup_push(ptr ${keyReg}, ptr @free)`)
    text vfty = vty
    text vkey = ''
    if SF_NAMES[vty] != null { vfty = 'struct'  vkey = vty }
    else if cgIsNestedElem(vty) { vfty = cgKeyFty(vty)  vkey = cgKeyEty(vty) }
    text v = cgJsonReadValue(vfty, vkey)

    // The entry is stored WITHOUT a retain: every JSON read hands back
    // a fresh value rather than an alias, the same reasoning the array
    // builder's push relies on. A duplicate key -- the only way this
    // is ever asked to overwrite -- still releases what the key
    // already mapped to, AFTER the set, which is claude.md #120's own
    // ordering.
    text countP = cgTmp()
    cgOut(`  ${countP} = getelementptr %struct._FestinaMap, ptr ${out}, i32 0, i32 0`)
    text entP = cgTmp()
    cgOut(`  ${entP} = getelementptr %struct._FestinaMap, ptr ${out}, i32 0, i32 1`)
    text capP = cgTmp()
    cgOut(`  ${capP} = getelementptr %struct._FestinaMap, ptr ${out}, i32 0, i32 2`)
    text tombP = cgTmp()
    cgOut(`  ${tombP} = getelementptr %struct._FestinaMap, ptr ${out}, i32 0, i32 3`)
    text entV = cgTmp()
    cgOut(`  ${entV} = load ptr, ptr ${entP}`)
    text capV = cgTmp()
    cgOut(`  ${capV} = load i64, ptr ${capP}`)
    text oldRaw = cgTmp()
    cgOut(`  ${oldRaw} = call i64 @festina_map_get(ptr ${entV}, i64 ${capV}, ptr ${keyReg}, i64 0)`)
    text oldPtr = cgTmp()
    cgOut(`  ${oldPtr} = inttoptr i64 ${oldRaw} to ptr`)
    text raw = cgMapToI64(v, cgElemLty(vty))
    cgOut(`  call void @festina_map_set(ptr ${countP}, ptr ${entP}, ptr ${capP}, ptr ${tombP}, ptr ${keyReg}, i64 ${raw})`)
    if cgElemIsRefcounted(vty) {
        cgOut(`  call void ${cgElemReleaseFn(vty)}(ptr ${oldPtr})`)
    } else if vty == 'text' {
        cgOut(`  call void @free(ptr ${oldPtr})`)
    }
    cgOut('  call void @festina_cleanup_pop()')
    cgOut(`  call void @free(ptr ${keyReg})`)
    cgOut(`  br label %${loopL}`)
    cgBlockLabel(endL)
    cgOut('  call void @festina_cleanup_pop()')
    cgOut(`  ret ptr ${out}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

text func cgFromJsonArrFn(ety:text) {
    text key = `arr:${ety}`
    if CG_FROMJSON[key] != null { return CG_FROMJSON[key] }
    text name = `@__festina_from_json_arr_${cgUid()}`
    CG_FROMJSON[key] = name

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define ptr ${name}(ptr %cursor) {`)
    cgBlockLabel('entry')
    text out = cgFreshHeader('%struct._FestinaArray')
    cgOut(`  call void @festina_cleanup_push(ptr ${out}, ptr ${cgReleaseFnFor('arr', ety)})`)
    cgOut('  call void @festina_json_array_start(ptr %cursor)')
    text first = cgTmp()
    cgOut(`  ${first} = alloca i8`)
    cgOut(`  store i8 1, ptr ${first}`)
    text elemLty = cgElemLty(ety)
    text esize = '8'
    if ety == 'bool' { esize = '1' }
    text slot = cgTmp()
    cgOut(`  ${slot} = alloca ${elemLty}`)
    text loopL = cgLabel('fromjson.aloop')
    text endL = cgLabel('fromjson.aend')
    text elemL = cgLabel('fromjson.aelem')
    cgOut(`  br label %${loopL}`)
    cgBlockLabel(loopL)
    text done = cgTmp()
    cgOut(`  ${done} = call i8 @festina_json_array_next(ptr %cursor, ptr ${first})`)
    text doneB = cgTmp()
    cgOut(`  ${doneB} = icmp ne i8 ${done}, 0`)
    cgOut(`  br i1 ${doneB}, label %${endL}, label %${elemL}`)
    cgBlockLabel(elemL)
    // Pushed with festina_array_push, the same helper `.push()` uses,
    // and never needing an ownership copy first: every JSON read
    // returns an already-fresh value rather than an alias.
    text efty = ety
    text ekey = ''
    if SF_NAMES[ety] != null { efty = 'struct'  ekey = ety }
    else if cgIsNestedElem(ety) { efty = cgKeyFty(ety)  ekey = cgKeyEty(ety) }
    text v = cgJsonReadValue(efty, ekey)
    cgOut(`  store ${elemLty} ${v}, ptr ${slot}`)
    cgOut(`  call void @festina_array_push(ptr ${out}, ptr null, i64 ${esize}, ptr ${slot})`)
    cgOut(`  br label %${loopL}`)
    cgBlockLabel(endL)
    cgOut('  call void @festina_cleanup_pop()')
    cgOut(`  ret ptr ${out}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

text func cgMapReleaseTrampoline(vty:text) {
    text name = `@__festina_maprelease_${cgUid()}`
    // Resolved before the body's temps, because resolving it may
    // generate the value type's own cascade -- whose temps come first.
    // A text value is freed rather than released, exactly as an array
    // element of the same type is.
    text releaseFn = cgElemReleaseFn(vty)

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${name}(i64 %raw, ptr %key) {`)
    cgBlockLabel('entry')
    text p = cgTmp()
    cgOut(`  ${p} = inttoptr i64 %raw to ptr`)
    cgOut(`  call void ${releaseFn}(ptr ${p})`)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

text func cgReleaseMapFn(vty:text) {
    if CG_MAP_REL[vty] != null { return CG_MAP_REL[vty] }
    text name = `@__festina_release_map_${cgUid()}`
    CG_MAP_REL[vty] = name
    text tramp = cgMapReleaseTrampoline(vty)

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${name}(ptr %payload) {`)
    cgBlockLabel('entry')
    text chk = cgTmp()
    cgOut(`  ${chk} = call i8 @festina_release_check(ptr %payload)`)
    text cond = cgTmp()
    cgOut(`  ${cond} = icmp ne i8 ${chk}, 0`)
    text freeL = cgLabel('relmap.free')
    text doneL = cgLabel('relmap.done')
    bool cyclic = cgIsCyclic(cgTypeKey('map', vty))
    text aliveL = doneL
    if cyclic { aliveL = cgLabel('relmap.alive') }
    cgOut(`  br i1 ${cond}, label %${freeL}, label %${aliveL}`)
    cgBlockLabel(freeL)
    text entP = cgTmp()
    cgOut(`  ${entP} = getelementptr %struct._FestinaMap, ptr %payload, i32 0, i32 1`)
    text ent = cgTmp()
    cgOut(`  ${ent} = load ptr, ptr ${entP}`)
    text capP = cgTmp()
    cgOut(`  ${capP} = getelementptr %struct._FestinaMap, ptr %payload, i32 0, i32 2`)
    text cap = cgTmp()
    cgOut(`  ${cap} = load i64, ptr ${capP}`)
    cgOut(`  call void @festina_map_for_each(ptr ${ent}, i64 ${cap}, ptr ${tramp})`)
    cgOut(`  call void @festina_map_free_entries(ptr ${ent}, i64 ${cap})`)
    text hdr = cgTmp()
    cgOut(`  ${hdr} = getelementptr i8, ptr %payload, i64 -8`)
    cgOut(`  call void @festina_free_z(ptr ${hdr})`)
    cgOut(`  br label %${doneL}`)
    if cyclic { cgCycleTrial(cgTypeKey('map', vty), aliveL, doneL) }
    cgBlockLabel(doneL)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

text func cgReleaseArrayFn(ety:text) {
    if CG_ARR_REL[ety] != null { return CG_ARR_REL[ety] }
    text name = `@__festina_release_array_${cgUid()}`
    CG_ARR_REL[ety] = name
    // The element's own release is resolved BEFORE this body starts,
    // because resolving it may GENERATE another cascade -- a struct
    // element's -- and that one's temps come first. Asking for it from
    // inside the element loop instead numbers the two functions the
    // other way round.
    text elemFn = cgElemReleaseFn(ety)

    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${name}(ptr %payload) {`)
    cgBlockLabel('entry')
    text chk = cgTmp()
    cgOut(`  ${chk} = call i8 @festina_release_check(ptr %payload)`)
    text cond = cgTmp()
    cgOut(`  ${cond} = icmp ne i8 ${chk}, 0`)
    text freeL = cgLabel('relarr.free')
    text doneL = cgLabel('relarr.done')
    // The same trial branch the struct wrapper grows, for an arr[T]
    // whose T sits on a cycle.
    bool cyclic = cgIsCyclic(cgTypeKey('arr', ety))
    text aliveL = doneL
    if cyclic { aliveL = cgLabel('relarr.alive') }
    cgOut(`  br i1 ${cond}, label %${freeL}, label %${aliveL}`)
    cgBlockLabel(freeL)
    text lenP = cgTmp()
    cgOut(`  ${lenP} = getelementptr %struct._FestinaArray, ptr %payload, i32 0, i32 0`)
    text lenV = cgTmp()
    cgOut(`  ${lenV} = load i64, ptr ${lenP}`)
    text dataP = cgTmp()
    cgOut(`  ${dataP} = getelementptr %struct._FestinaArray, ptr %payload, i32 0, i32 1`)
    text dataV = cgTmp()
    cgOut(`  ${dataV} = load ptr, ptr ${dataP}`)
    cgReleaseArrayElements(dataV, lenV, elemFn, cgElemLty(ety))
    cgOut(`  call void @festina_free_z(ptr ${dataV})`)
    text hdr = cgTmp()
    cgOut(`  ${hdr} = getelementptr i8, ptr %payload, i64 -8`)
    cgOut(`  call void @festina_free_z(ptr ${hdr})`)
    cgOut(`  br label %${doneL}`)
    if cyclic { cgCycleTrial(cgTypeKey('arr', ety), aliveL, doneL) }
    cgBlockLabel(doneL)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return name
}

bool func cgIsOwningRefcountedSource(e:Node) {
    if e == null { return false }
    if e.kind == 'ArrayLit' { return true }
    if e.kind == 'MapLit' { return true }
    // claude.md #173: see cgIsOwningTextSource's own note -- a ternary
    // is owning because cgTernary already normalized whichever arm ran.
    if e.kind == 'Ternary' { return true }
    return e.kind == 'Call'
}

// Whether a text VALUE owns its buffer. The expression usually
// answers, but not always: a text field read through an owning base is
// copied out (claude.md #117), so the node reads as a plain member
// access while the value holds a fresh buffer. Ask the value first.
bool func cgOwnsText(e:Node, v:Val) {
    if v.fresh { return true }
    return cgIsOwningTextSource(e)
}

// Whether a value about to be stored into a map entry already owns
// what it points at. The two entry families ask DIFFERENT questions: a
// refcounted entry wants to know whether a retain is owed, a `text`
// one whether a copy is -- and the predicates disagree, because a
// concatenation is an owning text source (claude.md #97: every `+` in
// a text context mallocs) while it is no kind of refcounted source at
// all. Asking the refcounted question about a text value copies a
// buffer that was already exclusively owned and drops the original,
// which is exactly the shape that leaked here before this existed.
bool func cgMapValOwns(vty:text, e:Node, v:Val) {
    if vty == 'text' { return cgOwnsText(e, v) }
    return cgOwnsRefcounted(e, v)
}

// The refcounted counterpart of cgOwnsText, and the same lesson a
// third time: the VALUE can own a reference its own expression does
// not. `makeRows()[0]` is a plain member access as a NODE, while the
// value it produced holds the +1 claude.md #119 minted for it -- so a
// `.n` off it has a reference to give back that no amount of looking
// at the syntax would reveal. Ask the value first.
bool func cgOwnsRefcounted(e:Node, v:Val) {
    if v.fresh { return true }
    return cgIsOwningRefcountedSource(e)
}

bool func cgIsOwningTextSource(e:Node) {
    if e == null { return false }
    // A call's result is a buffer nothing else holds, so storing it
    // needs no copy -- and, symmetrically, dropping it needs a free
    // (see cgFreeTextTemp). A string literal is the opposite: a
    // pointer into .rodata that every use of that literal shares.
    if e.kind == 'Call' { return true }
    // A template always hands back a fresh buffer -- cgTemplate
    // guarantees it, taking a festina_text_own copy in the one case
    // (a bare `${x}`) where it otherwise would not.
    if e.kind == 'TemplateLit' { return true }
    // claude.md #173: a ternary too -- NOT because both arms are
    // somehow guaranteed fresh (most are not), but because cgTernary
    // normalizes whichever arm actually ran into a genuinely owned
    // value BEFORE this is ever asked. Treating one as aliasing after
    // that is what leaked: the caller claimed the result once
    // whichever arm ran, so a fresh arm's own correct ownership got an
    // extra claim with nothing to balance it.
    if e.kind == 'Ternary' { return true }
    // In a text context `+` is concatenation, which is exactly one
    // @festina_str_concat and mallocs unconditionally: there is no
    // operand-passthrough path, not even for an empty operand. Leaving
    // it out means every binding of a concatenation copies a buffer
    // that was already exclusively owned and drops the original.
    if e.kind == 'BinOp' { return rawText(e, 'op') == '+' }
    if e.kind == 'Ternary' { return true }
    return false
}

// A text value that was produced fresh by an expression and is not
// owned by any binding has to be freed once it has been used, or every
// such call leaks. Only a call reaches this today.
// The refcounted counterpart of cgFreeTextTemp: a receiver the
// expression itself owns and is now finished with. `xs.length` on a
// BINDING reads and leaves it alone; on `s.split(sep).length` the
// array has no owner once the length is taken, and nothing else will
// ever release it.
void func cgReleaseOwnedReceiver(e:Node, v:Val) {
    if cgIsRefcounted(v.fty) == false { return }
    if cgOwnsRefcounted(e, v) == false { return }
    cgOut(`  call void ${cgReleaseFnFor(v.fty, cgRelKeyVal(v))}(ptr ${v.v})`)
}

// claude.md #118: a regex that this expression COMPILED is released
// where it is used. `regex(p, f)` hands back the memo's own +1; a
// /pattern/ literal's cached compilation is immortal, so releasing it
// here is a harmless no-op. A regex bound to a VARIABLE is an
// identifier at its use sites and is not released here -- its own
// binding's scope exit owns that reference.
void func cgFreeRegexTemp(e:Node, v:Val) {
    if v.fty != 'regex' { return }
    if e == null { return }
    if e.kind != 'Call' { return }
    cgOut(`  call void @festina_regex_free(ptr ${v.v})`)
}

void func cgFreeTextTemp(e:Node, v:Val) {
    if v.fty != 'text' { return }
    // The VALUE can own a buffer its own expression does not: a text
    // field read through an owning base was copied out (claude.md
    // #117), so the node reads as a plain member access and the value
    // holds a fresh buffer.
    if v.fresh == false {
        if cgIsOwningTextSource(e) == false { return }
    }
    cgOut(`  call void @free(ptr ${v.v})`)
}

void func cgPostfix(e:Node) {
    Node operand = childOf(e, 'operand')
    if operand == null || operand.kind != 'Identifier' {
        cgUnported('postfix on a non-identifier')
        return
    }
    text name = rawText(operand, 'name')
    text slot = cgSlotOf(name)
    if slot == '' || cgFtyOf(name) != 'int' {
        cgUnported(`postfix on ${name}`)
        return
    }
    text op = rawText(e, 'op')
    text ins = 'add'
    if op == '--' { ins = 'sub' }
    text cur = cgTmp()
    cgOut(`  ${cur} = load i64, ptr ${slot}`)
    text nxt = cgTmp()
    cgOut(`  ${nxt} = ${ins} i64 ${cur}, 1`)
    cgOut(`  store i64 ${nxt}, ptr ${slot}`)
}

void func cgWhile(s:Node) {
    // Labels are allocated cond, body, end -- the order
    // festina/codegen.py takes them in, and therefore the numbering.
    text condL = cgLabel('while.cond')
    text bodyL = cgLabel('while.body')
    text endL = cgLabel('while.end')
    cgOut(`  br label %${condL}`)
    cgBlockLabel(condL)
    Val c = cgExpr(childOf(s, 'test'))
    if CG_STUCK { return }
    text t = cgTmp()
    cgOut(`  ${t} = icmp ne i8 ${c.v}, 0`)
    cgOut(`  br i1 ${t}, label %${bodyL}, label %${endL}`)
    cgBlockLabel(bodyL)
    // A `while`'s continue goes to the CONDITION; a `for`'s goes to
    // the update, so the step still runs.
    CG_LOOPS.push(`${condL}|${endL}|${CG_LIVE.length}`)
    cgBlockInto(childOf(s, 'body'))
    CG_LOOPS.pop()
    if CG_TERM == false { cgOut(`  br label %${condL}`) }
    cgBlockLabel(endL)
    CG_TERM = false
}

void func cgReturn(s:Node) {
    Node v = childOf(s, 'value')
    if v == null {
        cgFreeFrom(0)
        cgFreeParams()
        cgOut('  ret void')
        CG_TERM = true
        return
    }
    // Through cgExprExpecting, not cgExpr: `return null` has no type
    // of its own and takes the FUNCTION's. Without that it stays the
    // untyped null pointer and the refcounted branch below never
    // fires -- which shows up as a missing `festina_retain(ptr null)`,
    // a runtime no-op that is nonetheless in the original's IR.
    text retKey = ''
    if FN_RETKEY[CG_FUNC_NAME] != null { retKey = FN_RETKEY[CG_FUNC_NAME] }
    Val r = cgExprExpecting(v, CG_FUNC_RET, retKey)
    if CG_STUCK { return }
    // Returning text hands the caller ownership, so the value is
    // copied BEFORE the locals are freed -- returning a local's own
    // buffer and then freeing it would hand back a dangling pointer.
    // The order here (own, free, ret) is the original's.
    text val = r.v
    // The refcounted counterpart: a struct/container handed back takes
    // its own reference BEFORE the scope frees run, because a returned
    // local is no longer excluded from that list. Retain-then-release-
    // everything nets out to exactly one surviving reference on every
    // path, which is what makes the exclusion unnecessary -- and it
    // covers a ternary or field read a name-based exclusion never
    // could.
    if cgIsRefcounted(r.fty) {
        // decisions.md #322's rule again: freshness belongs to the
        // VALUE, not only to the expression. `return 'x.png'` in a blob
        // function reads as a string literal, which owns nothing, and
        // holds a handle the coercion just minted, which owns
        // everything -- so the node-only test alone retains a reference
        // nobody ever gives back. Unreachable until a corpus file
        // returned a coerced handle, which media_churn.f does.
        if cgIsOwningRefcountedSource(v) == false && r.fresh == false {
            cgOut(`  call void @festina_retain(ptr ${val})`)
        }
    } else if r.fty == 'text' {
        if cgOwnsText(v, r) == false {
            text o = cgTmp()
            cgOut(`  ${o} = call ptr @festina_text_own(ptr ${val})`)
            val = o
        }
    }
    cgFreeFrom(0)
    cgFreeParams()
    cgOut(`  ret ${r.lty} ${val}`)
    CG_TERM = true
}

// ---------------------------------------------------------------------
// claude.md #195: threads.
//
// `thread NAME { ... }` compiles to a registered FestinaThreadHandle
// plus three real LLVM functions -- the on_load/on_message/on_exit
// adapters -- emitted whether or not the matching handler was declared,
// because a trivial `ret void` costs nothing and saves the C runtime a
// NULL check at every call site that reaches for one.
//
// Thread-private state is ordinary NAMESPACED globals
// (@__festina_thread_NAME_state_VAR), so every existing per-type
// storage decision applies to them unchanged. Only their initializer
// STORES are special: they run once inside on_load, on that thread's
// own OS thread, rather than in __festina_main -- the storage belongs
// to a thread that may not exist yet when __festina_main starts.
//
// What this port carries across a thread boundary so far is the
// scalars and text. Everything else -- a struct/arr/map/enum payload
// (each needing a generated deep-clone cascade), a pool, `.callback()`/
// `.reply()`, a thread's own DatabaseURL or HTTP handlers, a private
// function -- is refused by name rather than approximated.

// The payload descriptor for a thread-message type --
// '<fty>|<key>|<managed>' -- or '' for one this port cannot carry yet.
// The key half is a struct's own name or a container's element type,
// which is what a clone and a release cascade are generated from; the
// third is 'm' for a manually-managed payload and 'a' otherwise, which
// changes both ends of the journey and is not derivable from the type.
text func cgThreadDesc(t:Ty, manual:bool) {
    if t == null { return '' }
    text mf = 'a'
    if manual { mf = 'm' }
    if t.kind == 'prim' {
        text n = t.name
        if n == 'int' || n == 'float' || n == 'bool' || n == 'text' {
            return `${n}||${mf}`
        }
        // claude.md #198: the four handle types, each with a real
        // festina_*_clone of its own and no way to refer back to
        // itself -- so no cycle check and no generated cascade, unlike
        // a struct or a container.
        if n == 'blob' { return `blob||${mf}` }
        if n == 'img' { return `img||${mf}` }
        if n == 'aud' { return `aud||${mf}` }
        if n == 'url' { return `url||${mf}` }
        return ''
    }
    // A compound payload. claude.md #202: a MANUALLY-MANAGED one needs
    // no clone cascade at all, because nothing is cloned -- the
    // sender's own pointer is what travels -- while an ordinary one is
    // deep-cloned through the generated walk.
    text mg = cgManagedFty(t)
    if mg == 'struct' { return `struct|${t.name}|${mf}` }
    if mg == 'enum' { return `enum|${t.name}|${mf}` }
    if mg == 'arr' || mg == 'map' {
        text k = cgEtyOfTy(t)
        if k == '' { return '' }
        return `${mg}|${k}|${mf}`
    }
    return ''
}

// The second half of a payload's type, as every other cascade spells
// one: a struct's or an enum's own name, a container's element type.
text func cgDescKey(desc:text) {
    if desc == '' { return '' }
    arr[text] parts = desc.split('|')
    if parts.length < 2 { return '' }
    return parts[1]
}

text func cgDescFty(desc:text) {
    if desc == '' { return '' }
    return desc.split('|')[0]
}

// claude.md #202: whether the payload is the sender's OWN pointer
// rather than a copy of what it points at. Nothing on either side's
// automatic bookkeeping ever touches a manually-managed value's
// refcount, which is exactly what makes sharing one across a thread
// boundary sound: there is no non-atomic increment for two threads to
// race on.
bool func cgDescManual(desc:text) {
    if desc == '' { return false }
    arr[text] parts = desc.split('|')
    if parts.length < 3 { return false }
    return parts[2] == 'm'
}

// claude.md #197/#198: whether this payload's own value is ALREADY the
// exact `ptr` a queue carries, so nothing wraps it. A scalar is the
// only shape that needs a box at all.
bool func cgDescPassthrough(desc:text) {
    text f = cgDescFty(desc)
    if f == 'text' { return true }
    if f == 'struct' || f == 'arr' || f == 'map' || f == 'enum' { return true }
    return f == 'blob' || f == 'img' || f == 'aud' || f == 'url'
}

// A fresh, INDEPENDENT copy of a value, which is the whole safety
// argument behind "deep clone, never a shared pointer". `val` itself is
// borrowed and never touched.
text func cgThreadCloneValue(val:text, desc:text) {
    // claude.md #202: the one exception -- a manually-managed value's
    // own raw pointer becomes the payload directly. See cgDescManual.
    if cgDescManual(desc) { return val }
    text fty = cgDescFty(desc)
    if fty == 'text' {
        text owned = cgTmp()
        cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${val})`)
        return owned
    }
    if fty == 'blob' {
        text cb = cgTmp()
        cgOut(`  ${cb} = call ptr @festina_blob_clone(ptr ${val})`)
        return cb
    }
    if fty == 'img' {
        CG_USES_GRAPHICS_CODE = true
        text ci = cgTmp()
        cgOut(`  ${ci} = call ptr @festina_image_clone(ptr ${val})`)
        return ci
    }
    if fty == 'aud' {
        CG_USES_AUDIO = true
        text ca = cgTmp()
        cgOut(`  ${ca} = call ptr @festina_audio_clone(ptr ${val})`)
        return ca
    }
    if fty == 'url' {
        text cu = cgTmp()
        cgOut(`  ${cu} = call ptr @festina_url_clone(ptr ${val})`)
        return cu
    }
    // claude.md #197: a struct, a container or an enum, through the
    // generated walk. Already a fresh, independent top-level
    // allocation, which is why nothing wraps it further.
    if fty == 'struct' || fty == 'arr' || fty == 'map' || fty == 'enum' {
        // Minted before the function is resolved -- see cgCloneValue.
        text cc = cgTmp()
        text cfn = cgCloneFnFor(fty, cgDescKey(desc))
        if cfn == '' { return val }
        cgOut(`  ${cc} = call ptr ${cfn}(ptr ${val})`)
        return cc
    }
    // A scalar is already its own independent copy the moment it is in
    // a register; there is nothing to clone.
    return val
}

// Turns a value into the single `void *payload` festina_thread_post
// carries. A passthrough type needs no separate wrapper -- the clone IS
// the payload; a scalar rides in a fresh malloc'd 8-byte box holding
// its raw bit pattern.
text func cgThreadBox(val:text, desc:text) {
    if cgDescPassthrough(desc) { return cgThreadCloneValue(val, desc) }
    text fty = cgDescFty(desc)
    text box = cgTmp()
    cgOut(`  ${box} = call ptr @malloc(i64 8)`)
    cgOut(`  store ${cgLtyOf(fty)} ${val}, ptr ${box}`)
    return box
}

// The mirror, assigning straight into `dest` -- an arbitrary register
// name rather than a fresh temp, so an adapter's unboxed parameter
// appears under the EXACT `%arg.<name>` the ordinary parameter binding
// already expects and needs no awareness it came from a queue. For a
// passthrough type the box pointer itself IS the value, so this is a
// no-op pointer alias; the `add x, 0` beneath it is the scalar
// counterpart of the same trick.
void func cgThreadUnboxInto(box:text, desc:text, dest:text) {
    if cgDescPassthrough(desc) {
        cgOut(`  ${dest} = getelementptr i8, ptr ${box}, i64 0`)
        return
    }
    text fty = cgDescFty(desc)
    text lty = cgLtyOf(fty)
    text t = cgTmp()
    cgOut(`  ${t} = load ${lty}, ptr ${box}`)
    if lty == 'double' {
        cgOut(`  ${dest} = fadd double ${t}, 0.0`)
        return
    }
    cgOut(`  ${dest} = add ${lty} ${t}, 0`)
}

// What the receiving side calls to release ONE payload once its handler
// has consumed it.
//
// A manually-managed payload is checked FIRST and wins over every other
// case: it is the sender's own pointer, never a clone, so the receiver
// must not release it at all.
text func cgThreadReleaseFn(desc:text) {
    if cgDescManual(desc) { return '@festina_noop_release' }
    text f = cgDescFty(desc)
    // A handle carries the ordinary refcount header, so its own
    // destructor is what balances the clone -- the same function every
    // non-thread release site for that type already calls.
    if f == 'blob' || f == 'img' || f == 'aud' || f == 'url' {
        return cgReleaseFnFor(f, '')
    }
    // A cloned struct, container or enum carries the ordinary refcount
    // header every other value of its type does, so its own cascade is
    // what balances the clone.
    if f == 'struct' || f == 'arr' || f == 'map' || f == 'enum' {
        return cgReleaseFnFor(f, cgDescKey(desc))
    }
    // A plain box and an owned text buffer are both a single malloc,
    // and the text buffer IS the payload rather than something wrapped
    // in one, so `@free` is exactly right for both.
    return '@free'
}

// ---------------------------------------------------------------------
// claude.md #151/#162: HTTP.
//
// An `http` value is one runtime-owned record holding a url, a method,
// a code, a headers map and a body -- built here and read back through
// dedicated accessors, never laid out by this compiler.

// `.send()`/`.socket.send()`'s `data:any` argument, and an http
// literal's own `body`. Every type with a text form goes through
// cgToText; a blob, an img and an aud send their RAW BYTES instead,
// because a body is far more likely to be genuinely binary than a
// log() argument ever is.
//
// Three answers and no tuple to carry them in: the bytes, their
// length, and -- when this conversion allocated a scratch buffer of
// its own -- the buffer to free once the bytes have actually been
// used. It is '' when the pointer aliases something the caller already
// owns.
text CG_BODY_PTR = ''
text CG_BODY_LEN = ''
text CG_BODY_TEMP = ''

void func cgSendableBody(v:Val) {
    CG_BODY_PTR = ''
    CG_BODY_LEN = ''
    CG_BODY_TEMP = ''
    if v.fty == 'blob' || v.fty == 'img' || v.fty == 'aud' {
        text fn = 'festina_blob_bytes'
        if v.fty == 'aud' {
            CG_USES_AUDIO = true
            fn = 'festina_audio_bytes'
        } else if v.fty == 'img' {
            CG_USES_GRAPHICS_CODE = true
            fn = 'festina_image_bytes'
        }
        text lenP = cgTmp()
        cgOut(`  ${lenP} = alloca i64`)
        text data = cgTmp()
        cgOut(`  ${data} = call ptr @${fn}(ptr ${v.v}, ptr ${lenP})`)
        text lenV = cgTmp()
        cgOut(`  ${lenV} = load i64, ptr ${lenP}`)
        CG_BODY_PTR = data
        CG_BODY_LEN = lenV
        return
    }
    Val t = cgToText(v)
    if CG_STUCK { return }
    text ln = cgTmp()
    cgOut(`  ${ln} = call i64 @strlen(ptr ${t.v})`)
    CG_BODY_PTR = t.v
    CG_BODY_LEN = ln
    // A text receiver's own buffer is the caller's; anything else was
    // converted into a buffer this call site now owns.
    if v.fty != 'text' { CG_BODY_TEMP = t.v }
}

// `http x = {...}`, and `req.send({...})`'s own inline form. Entries
// are emitted in SOURCE order, and a key never mentioned keeps
// festina_http_literal_new's own default for it -- an empty text for
// url and method, the int null for code, an empty map for headers, no
// body and no callback.
Val func cgHttpLit(e:Node) {
    Val none
    CG_USES_HTTP = true
    text urlVal = cgStringConst('')
    text methodVal = cgStringConst('')
    text codeVal = cgNullValue('int')
    text headersVal = 'null'
    text bodyPtr = 'null'
    text bodyLen = '0'
    text cbVal = 'null'
    // The releases owed once the literal has been built. They cannot
    // run inside the loop: festina_http_literal_new has not copied
    // anything yet, and freeing a body before the call that reads it
    // would hand the runtime released memory.
    arr[Node] cleanE = []
    arr[Val] cleanV = []
    arr[text] cleanTemp = []
    arr[bool] cleanRel = []
    arr[Node] entries = listOf(e, 'entries')
    int i = 0
    while i < entries.length {
        Node kn = childOf(entries[i], 'a')
        if kn == null || kn.kind != 'StringLit' {
            cgUnported('an http literal key that is not a name')
            return none
        }
        text k = rawText(kn, 'value')
        Node vn = childOf(entries[i], 'b')
        if k == 'url' || k == 'method' {
            Val v = cgExpr(vn)
            if CG_STUCK { return none }
            Val t = cgToText(v)
            if CG_STUCK { return none }
            if k == 'url' { urlVal = t.v } else { methodVal = t.v }
            // The PRE-conversion value is what the cleanup asks about,
            // which is the original's own spelling: a text argument
            // makes the conversion a no-op and the two are the same
            // pointer anyway.
            cleanE.push(vn)
            cleanV.push(v)
            cleanTemp.push('')
            cleanRel.push(false)
        } else if k == 'code' {
            Val v = cgExpr(vn)
            if CG_STUCK { return none }
            codeVal = v.v
        } else if k == 'headers' {
            Val v = cgExpr(vn)
            if CG_STUCK { return none }
            // festina_http_literal_new takes OWNERSHIP of the map. A
            // fresh literal or a call result hands its own reference
            // straight in; an existing binding -- the common case --
            // needs one extra retain first, or the literal and the
            // binding would share a single claim on it.
            if cgIsOwningRefcountedSource(vn) == false {
                cgOut(`  call void @festina_retain(ptr ${v.v})`)
            }
            headersVal = v.v
        } else if k == 'body' {
            Val v = cgExpr(vn)
            if CG_STUCK { return none }
            cgSendableBody(v)
            if CG_STUCK { return none }
            bodyPtr = CG_BODY_PTR
            bodyLen = CG_BODY_LEN
            cleanE.push(vn)
            cleanV.push(v)
            cleanTemp.push(CG_BODY_TEMP)
            cleanRel.push(cgIsRefcounted(v.fty) && cgIsOwningRefcountedSource(vn))
        } else if k == 'callback' {
            // claude.md #163: a bare function pointer, and a declared
            // function is immortal for the process -- so there is
            // nothing to retain, release or free, and the value is
            // used exactly as emitted.
            Val v = cgExpr(vn)
            if CG_STUCK { return none }
            cbVal = v.v
        } else {
            cgUnported(`an http literal key ${k}`)
            return none
        }
        i++
    }
    text out = cgTmp()
    cgOut(`  ${out} = call ptr @festina_http_literal_new(ptr ${urlVal}, ptr ${methodVal}, i64 ${codeVal}, ptr ${headersVal}, ptr ${bodyPtr}, i64 ${bodyLen}, ptr ${cbVal})`)
    int c = 0
    while c < cleanE.length {
        if cleanTemp[c] != '' {
            cgOut(`  call void @free(ptr ${cleanTemp[c]})`)
        }
        if cleanRel[c] {
            Val cv = cleanV[c]
            cgOut(`  call void ${cgReleaseFnFor(cv.fty, cgRelKeyVal(cv))}(ptr ${cv.v})`)
        } else {
            cgFreeTextTemp(cleanE[c], cleanV[c])
        }
        c++
    }
    Val r = cgVal(out, 'ptr', 'http')
    r.fresh = true
    return r
}

// claude.md #151/#164: `.send()`, in its three forms.
//
// The receiver is emitted HERE rather than by the caller, because it
// may be a bare `{...}` -- `{...}.send()`, and the `http {...}`
// statement form desugars to exactly that -- which has no meaning of
// its own in an expression position.
Val func cgHttpSend(e:Node, recv:Node, args:arr[Node]) {
    Val none
    if recv == null {
        cgUnported('.send() with no receiver')
        return none
    }
    Val obj
    if recv.kind == 'MapLit' {
        obj = cgHttpLit(recv)
    } else {
        obj = cgExpr(recv)
    }
    if CG_STUCK { return none }
    if obj.fty == 'http' {
        CG_USES_HTTP = true
        // Overloaded by ARITY. With no argument this is the CLIENT
        // side: an outbound request built from the receiver's own url,
        // method, headers and body, answered into the same value.
        if args.length == 0 {
            // Every program reaching here needs TLS linked: a URL's
            // scheme is a runtime string, and no compiler can read it
            // in advance.
            CG_USES_HTTPS = true
            // Through the dispatcher rather than the blocking send:
            // it reads the value's own `.callback` at run time and
            // decides blocking against a background worker from there.
            cgOut(`  call void @festina_http_send_client_dispatch(ptr ${obj.v})`)
            cgHttpSendReleaseReceiver(recv, obj)
            return cgVal('0', 'void', 'void')
        }
        if args.length != 1 {
            cgUnported(`.send() with ${args.length} arguments`)
            return none
        }
        // The SERVER side: answer this live connection with a response
        // either already in hand or built inline right here.
        Val res = cgExprExpecting(args[0], 'http', '')
        if CG_STUCK { return none }
        if res.fty != 'http' {
            cgUnported(`.send() of ${res.fty}`)
            return none
        }
        cgOut(`  call void @festina_http_send(ptr ${obj.v}, ptr ${res.v})`)
        if cgIsOwningRefcountedSource(args[0]) {
            cgOut(`  call void @festina_release_http(ptr ${res.v})`)
        }
        cgHttpSendReleaseReceiver(recv, obj)
        return cgVal('0', 'void', 'void')
    }
    if obj.fty == 'socket' {
        CG_USES_HTTP = true
        if args.length != 1 {
            cgUnported(`.send() with ${args.length} arguments on a socket`)
            return none
        }
        Val d = cgExpr(args[0])
        if CG_STUCK { return none }
        // A blob goes as a BINARY frame; everything else as a text one,
        // through the same text form log() would give it.
        if d.fty == 'blob' {
            text lenP = cgTmp()
            cgOut(`  ${lenP} = alloca i64`)
            text dataP = cgTmp()
            cgOut(`  ${dataP} = call ptr @festina_blob_bytes(ptr ${d.v}, ptr ${lenP})`)
            text lenV = cgTmp()
            cgOut(`  ${lenV} = load i64, ptr ${lenP}`)
            cgOut(`  call void @festina_socket_send_binary(ptr ${obj.v}, ptr ${dataP}, i64 ${lenV})`)
        } else {
            Val t = cgToText(d)
            if CG_STUCK { return none }
            cgOut(`  call void @festina_socket_send_text(ptr ${obj.v}, ptr ${t.v})`)
            if d.fty != 'text' { cgOut(`  call void @free(ptr ${t.v})`) }
        }
        if cgIsRefcounted(d.fty) && cgIsOwningRefcountedSource(args[0]) {
            cgOut(`  call void ${cgReleaseFnFor(d.fty, cgRelKeyVal(d))}(ptr ${d.v})`)
        } else {
            cgFreeTextTemp(args[0], d)
        }
        cgReleaseOwnedReceiver(recv, obj)
        return cgVal('0', 'void', 'void')
    }
    cgUnported(`.send() on ${obj.fty}`)
    return none
}

// `.send()`'s own receiver release. An http value is always
// refcounted, so unlike the generic one this asks only about ownership
// -- and an anonymous `{...}.send()`, with no binding anywhere to
// release it later, is exactly the case that needs asking.
void func cgHttpSendReleaseReceiver(recv:Node, obj:Val) {
    if cgIsOwningRefcountedSource(recv) {
        cgOut(`  call void @festina_release_http(ptr ${obj.v})`)
    }
}

// The request's fixed-shape methods -- everything except `send()`,
// whose optional argument and any-typed payload need their own path.
Val func cgHttpMethod(m:text, recv:Node, obj:Val, args:arr[Node]) {
    Val none
    CG_USES_HTTP = true
    if m == 'ok' {
        cgOut(`  call void @festina_http_ok(ptr ${obj.v})`)
        cgReleaseOwnedReceiver(recv, obj)
        return cgVal('0', 'void', 'void')
    }
    if m == 'upgrade' {
        cgOut(`  call void @festina_http_upgrade(ptr ${obj.v})`)
        cgReleaseOwnedReceiver(recv, obj)
        return cgVal('0', 'void', 'void')
    }
    if m == 'redirect' {
        if args.length != 1 {
            cgUnported(`.redirect() with ${args.length} arguments`)
            return none
        }
        Val u = cgExpr(args[0])
        if CG_STUCK { return none }
        cgOut(`  call void @festina_http_redirect(ptr ${obj.v}, ptr ${u.v})`)
        cgFreeTextTemp(args[0], u)
        cgReleaseOwnedReceiver(recv, obj)
        return cgVal('0', 'void', 'void')
    }
    text fn = 'festina_http_to_blob'
    text rf = 'blob'
    if m == 'toImg' {
        CG_USES_GRAPHICS_CODE = true
        fn = 'festina_http_to_img'
        rf = 'img'
    } else if m == 'toAud' {
        CG_USES_AUDIO = true
        fn = 'festina_http_to_aud'
        rf = 'aud'
    } else if m == 'toText' {
        fn = 'festina_http_to_text'
        rf = 'text'
    }
    text out = cgTmp()
    cgOut(`  ${out} = call ptr @${fn}(ptr ${obj.v})`)
    cgReleaseOwnedReceiver(recv, obj)
    return cgVal(out, 'ptr', rf)
}

// ---------------------------------------------------------------------
// claude.md #197/#198: the CLONE cascades.
//
// The whole safety argument behind "deep clone, never a shared
// pointer" is that a value crossing a thread boundary is a fresh,
// independent allocation on the other side. For a scalar that is free;
// for a handle the runtime has a clone of its own; for a struct, a
// container or an enum it is a generated walk, the clone-side mirror of
// the release cascade.
//
// Cached by the same key its release is, and the cache write happens
// BEFORE the walk -- a self-referencing type would otherwise generate a
// second function forever. (The analyzer already refuses to send a
// genuinely cyclic value, because a naive recursive clone would loop on
// the VALUE; this guard is about the TYPE graph.)
map[text] CG_STRUCT_CLONE = {}
map[text] CG_ARR_CLONE = {}
map[text] CG_MAP_CLONE = {}
map[text] CG_ENUM_CLONE = {}

text func cgCloneFnFor(fty:text, key:text) {
    if fty == 'struct' { return cgCloneStructFn(key) }
    if fty == 'arr' { return cgCloneArrayFn(key) }
    if fty == 'map' { return cgCloneMapFn(key) }
    if fty == 'enum' { return cgCloneEnumFn(key) }
    return ''
}

// One value, cloned. `key` is the second half of its type, as every
// other cascade spells one.
text func cgCloneValue(val:text, fty:text, key:text) {
    if fty == 'text' {
        text o = cgTmp()
        cgOut(`  ${o} = call ptr @festina_text_own(ptr ${val})`)
        return o
    }
    if fty == 'blob' {
        text o = cgTmp()
        cgOut(`  ${o} = call ptr @festina_blob_clone(ptr ${val})`)
        return o
    }
    if fty == 'img' {
        CG_USES_GRAPHICS_CODE = true
        text o = cgTmp()
        cgOut(`  ${o} = call ptr @festina_image_clone(ptr ${val})`)
        return o
    }
    if fty == 'aud' {
        CG_USES_AUDIO = true
        text o = cgTmp()
        cgOut(`  ${o} = call ptr @festina_audio_clone(ptr ${val})`)
        return o
    }
    if fty == 'url' {
        text o = cgTmp()
        cgOut(`  ${o} = call ptr @festina_url_clone(ptr ${val})`)
        return o
    }
    if fty == 'struct' || fty == 'arr' || fty == 'map' || fty == 'enum' {
        // The temp is minted BEFORE the function is resolved, and that
        // order is the original's: resolving may GENERATE the cascade,
        // whose own temps then come after this one rather than before.
        text o = cgTmp()
        text fn = cgCloneFnFor(fty, key)
        if fn == '' { return val }
        cgOut(`  ${o} = call ptr ${fn}(ptr ${val})`)
        return o
    }
    // A scalar is already its own independent copy the moment it is in
    // a register, and a font's storage lives for the process.
    return val
}

// The same, given only an ELEMENT type -- the spelling a container's
// slots carry.
text func cgCloneElem(val:text, ety:text) {
    if SF_NAMES[ety] != null { return cgCloneValue(val, 'struct', ety) }
    if EN_MEMBERS[ety] != null { return cgCloneValue(val, 'enum', ety) }
    if cgIsNestedElem(ety) { return cgCloneValue(val, cgKeyFty(ety), cgKeyEty(ety)) }
    return cgCloneValue(val, ety, '')
}

// A struct: a fresh header -- widened when this struct is a member of a
// pure-struct enum -- and every field cloned across. No null check: a
// struct-typed binding always has real storage the moment it is
// declared, unlike an enum-typed one.
text func cgCloneStructFn(sname:text) {
    text fn = `@__festina_clone_struct_${sname}`
    if CG_STRUCT_CLONE[sname] != null { return fn }
    CG_STRUCT_CLONE[sname] = fn
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define ptr ${fn}(ptr %src) {`)
    cgBlockLabel('entry')
    text dst = cgFreshHeaderTagged(`%struct.${sname}`, cgStructTag(sname))
    arr[text] fnames = []
    if SF_NAMES[sname] != '' { fnames = SF_NAMES[sname].split('|') }
    int i = 0
    while i < fnames.length {
        text fk = `${sname}.${fnames[i]}`
        text flty = SF_LTY[fk]
        text srcP = cgTmp()
        cgOut(`  ${srcP} = getelementptr %struct.${sname}, ptr %src, i32 0, i32 ${SF_IDX[fk]}`)
        text srcV = cgTmp()
        cgOut(`  ${srcV} = load ${flty}, ptr ${srcP}`)
        text fkey = ''
        if SF_ETY[fk] != null { fkey = SF_ETY[fk] }
        if SF_FTY[fk] == 'struct' || SF_FTY[fk] == 'enum' { fkey = SF_SNAME[fk] }
        text cloned = cgCloneValue(srcV, SF_FTY[fk], fkey)
        text dstP = cgTmp()
        cgOut(`  ${dstP} = getelementptr %struct.${sname}, ptr ${dst}, i32 0, i32 ${SF_IDX[fk]}`)
        cgOut(`  store ${flty} ${cloned}, ptr ${dstP}`)
        i++
    }
    cgOut(`  ret ptr ${dst}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return fn
}

// An array: a fresh header, a fresh buffer of the same size, and a
// plain counted loop cloning each element across.
text func cgCloneArrayFn(ety:text) {
    if CG_ARR_CLONE[ety] != null { return CG_ARR_CLONE[ety] }
    text fn = `@__festina_clone_array_${cgUid()}`
    CG_ARR_CLONE[ety] = fn
    text elemLty = cgElemLty(ety)
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define ptr ${fn}(ptr %src) {`)
    cgBlockLabel('entry')
    text dst = cgFreshHeader('%struct._FestinaArray')
    text srcLenP = cgTmp()
    cgOut(`  ${srcLenP} = getelementptr %struct._FestinaArray, ptr %src, i32 0, i32 0`)
    text lenV = cgTmp()
    cgOut(`  ${lenV} = load i64, ptr ${srcLenP}`)
    text dstLenP = cgTmp()
    cgOut(`  ${dstLenP} = getelementptr %struct._FestinaArray, ptr ${dst}, i32 0, i32 0`)
    cgOut(`  store i64 ${lenV}, ptr ${dstLenP}`)
    text srcDataF = cgTmp()
    cgOut(`  ${srcDataF} = getelementptr %struct._FestinaArray, ptr %src, i32 0, i32 1`)
    text srcData = cgTmp()
    cgOut(`  ${srcData} = load ptr, ptr ${srcDataF}`)
    text esz = cgTmp()
    cgOut(`  ${esz} = getelementptr ${elemLty}, ptr null, i64 1`)
    text eszi = cgTmp()
    cgOut(`  ${eszi} = ptrtoint ptr ${esz} to i64`)
    text total = cgTmp()
    cgOut(`  ${total} = mul i64 ${eszi}, ${lenV}`)
    text dstData = cgTmp()
    cgOut(`  ${dstData} = call ptr @malloc(i64 ${total})`)
    text dstDataF = cgTmp()
    cgOut(`  ${dstDataF} = getelementptr %struct._FestinaArray, ptr ${dst}, i32 0, i32 1`)
    cgOut(`  store ptr ${dstData}, ptr ${dstDataF}`)

    text idxSlot = cgTmp()
    cgOut(`  ${idxSlot} = alloca i64`)
    cgOut(`  store i64 0, ptr ${idxSlot}`)
    text condL = cgLabel('clonearr.loopcond')
    text bodyL = cgLabel('clonearr.loopbody')
    text endL = cgLabel('clonearr.loopend')
    cgOut(`  br label %${condL}`)
    cgBlockLabel(condL)
    text idxV = cgTmp()
    cgOut(`  ${idxV} = load i64, ptr ${idxSlot}`)
    text more = cgTmp()
    cgOut(`  ${more} = icmp slt i64 ${idxV}, ${lenV}`)
    cgOut(`  br i1 ${more}, label %${bodyL}, label %${endL}`)
    cgBlockLabel(bodyL)
    text srcEP = cgTmp()
    cgOut(`  ${srcEP} = getelementptr ${elemLty}, ptr ${srcData}, i64 ${idxV}`)
    text srcEV = cgTmp()
    cgOut(`  ${srcEV} = load ${elemLty}, ptr ${srcEP}`)
    text clonedE = cgCloneElem(srcEV, ety)
    text dstEP = cgTmp()
    cgOut(`  ${dstEP} = getelementptr ${elemLty}, ptr ${dstData}, i64 ${idxV}`)
    cgOut(`  store ${elemLty} ${clonedE}, ptr ${dstEP}`)
    text nxt = cgTmp()
    cgOut(`  ${nxt} = add i64 ${idxV}, 1`)
    cgOut(`  store i64 ${nxt}, ptr ${idxSlot}`)
    cgOut(`  br label %${condL}`)
    cgBlockLabel(endL)
    cgOut(`  ret ptr ${dst}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return fn
}

// A map: a fresh, empty header handed to the runtime's own walk, which
// strdups each key and calls a per-value-type trampoline for each
// value. Entries are opaque to this compiler -- only the runtime knows
// how to read a bucket -- so, exactly as for release, this cannot be a
// raw loop the way an array's is.
text func cgCloneMapFn(vty:text) {
    if CG_MAP_CLONE[vty] != null { return CG_MAP_CLONE[vty] }
    text fn = `@__festina_clone_map_${cgUid()}`
    CG_MAP_CLONE[vty] = fn
    text tramp = cgMapCloneTrampoline(vty)
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define ptr ${fn}(ptr %src) {`)
    cgBlockLabel('entry')
    text dst = cgFreshHeader('%struct._FestinaMap')
    text srcEntF = cgTmp()
    cgOut(`  ${srcEntF} = getelementptr %struct._FestinaMap, ptr %src, i32 0, i32 1`)
    text srcEnt = cgTmp()
    cgOut(`  ${srcEnt} = load ptr, ptr ${srcEntF}`)
    text srcCapP = cgTmp()
    cgOut(`  ${srcCapP} = getelementptr %struct._FestinaMap, ptr %src, i32 0, i32 2`)
    text srcCap = cgTmp()
    cgOut(`  ${srcCap} = load i64, ptr ${srcCapP}`)
    text dstCountP = cgTmp()
    cgOut(`  ${dstCountP} = getelementptr %struct._FestinaMap, ptr ${dst}, i32 0, i32 0`)
    text dstEntP = cgTmp()
    cgOut(`  ${dstEntP} = getelementptr %struct._FestinaMap, ptr ${dst}, i32 0, i32 1`)
    text dstCapP = cgTmp()
    cgOut(`  ${dstCapP} = getelementptr %struct._FestinaMap, ptr ${dst}, i32 0, i32 2`)
    text dstTombP = cgTmp()
    cgOut(`  ${dstTombP} = getelementptr %struct._FestinaMap, ptr ${dst}, i32 0, i32 3`)
    cgOut(`  call void @festina_map_clone(ptr ${srcEnt}, i64 ${srcCap}, ptr ${dstCountP}, ptr ${dstEntP}, ptr ${dstCapP}, ptr ${dstTombP}, ptr ${tramp})`)
    cgOut(`  ret ptr ${dst}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return fn
}

// The i64-in, i64-out callback the map walk takes: unpack the raw slot
// into the value's real shape, clone it, pack it back down.
text func cgMapCloneTrampoline(vty:text) {
    text fn = `@__festina_map_clone_value_${cgUid()}`
    text vlty = cgElemLty(vty)
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define i64 ${fn}(i64 %raw) {`)
    cgBlockLabel('entry')
    text v = cgMapFromI64('%raw', vlty)
    text cloned = cgCloneElem(v, vty)
    text packed = cgMapToI64(cloned, vlty)
    cgOut(`  ret i64 ${packed}`)
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return fn
}

// An enum: the clone-side mirror of its release, with the same
// pure-struct against mixed split.
//
// An enum-typed value reads null until assigned, so both shapes check
// for that first -- unlike a plain struct clone, which never needs one.
text func cgCloneEnumFn(ename:text) {
    text fn = `@__festina_clone_enum_${ename}`
    if CG_ENUM_CLONE[ename] != null { return fn }
    CG_ENUM_CLONE[ename] = fn
    arr[text] ms = EN_MEMBERS[ename].split('|')
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define ptr ${fn}(ptr %src) {`)
    cgBlockLabel('entry')
    text isNull = cgTmp()
    cgOut(`  ${isNull} = icmp eq ptr %src, null`)
    text nullL = cgLabel('cloneenum.null')
    text okL = cgLabel('cloneenum.nonnull')
    cgOut(`  br i1 ${isNull}, label %${nullL}, label %${okL}`)
    cgBlockLabel(nullL)
    cgOut('  ret ptr null')
    cgBlockLabel(okL)
    if EN_PURE[ename] != null {
        text tagP = cgTmp()
        cgOut(`  ${tagP} = getelementptr i8, ptr %src, i64 -16`)
        text tag = cgTmp()
        cgOut(`  ${tag} = load ptr, ptr ${tagP}`)
        int i = 0
        while i < ms.length {
            text matchL = cgLabel(`cloneenum.match${i}`)
            text contL = cgLabel(`cloneenum.cont${i}`)
            text cmp = cgTmp()
            cgOut(`  ${cmp} = icmp eq ptr ${tag}, ${cgEnumTagConst(ms[i])}`)
            cgOut(`  br i1 ${cmp}, label %${matchL}, label %${contL}`)
            cgBlockLabel(matchL)
            text cm = cgTmp()
            cgOut(`  ${cm} = call ptr ${cgCloneStructFn(ms[i])}(ptr %src)`)
            cgOut(`  ret ptr ${cm}`)
            cgBlockLabel(contL)
            i++
        }
        cgOut('  unreachable')
    } else {
        text srcTagP = cgTmp()
        cgOut(`  ${srcTagP} = getelementptr %struct._FestinaEnumBox, ptr %src, i32 0, i32 0`)
        text tag = cgTmp()
        cgOut(`  ${tag} = load ptr, ptr ${srcTagP}`)
        text srcValP = cgTmp()
        cgOut(`  ${srcValP} = getelementptr %struct._FestinaEnumBox, ptr %src, i32 0, i32 1`)
        text raw = cgTmp()
        cgOut(`  ${raw} = load i64, ptr ${srcValP}`)
        text dst = cgFreshHeader('%struct._FestinaEnumBox')
        text dstTagP = cgTmp()
        cgOut(`  ${dstTagP} = getelementptr %struct._FestinaEnumBox, ptr ${dst}, i32 0, i32 0`)
        cgOut(`  store ptr ${tag}, ptr ${dstTagP}`)
        text dstValP = cgTmp()
        cgOut(`  ${dstValP} = getelementptr %struct._FestinaEnumBox, ptr ${dst}, i32 0, i32 1`)
        text doneL = cgLabel('cloneenum.done')
        int j = 0
        while j < ms.length {
            text matchL = cgLabel(`cloneenum.vmatch${j}`)
            text contL = cgLabel(`cloneenum.vcont${j}`)
            text cmp = cgTmp()
            cgOut(`  ${cmp} = icmp eq ptr ${tag}, ${cgEnumTagConst(ms[j])}`)
            cgOut(`  br i1 ${cmp}, label %${matchL}, label %${contL}`)
            cgBlockLabel(matchL)
            text mfty = cgEnumMemberFty(ms[j])
            text inner = cgMapFromI64(raw, cgLtyOf(mfty))
            text clonedInner = cgCloneValue(inner, mfty, cgEnumMemberKey(ms[j]))
            text packed = cgMapToI64(clonedInner, cgLtyOf(mfty))
            cgOut(`  store i64 ${packed}, ptr ${dstValP}`)
            cgOut(`  br label %${doneL}`)
            cgBlockLabel(contL)
            j++
        }
        cgOut('  unreachable')
        cgBlockLabel(doneL)
        cgOut(`  ret ptr ${dst}`)
    }
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return fn
}

// Releases a postMessage argument once the box already holds an
// independent copy of it. `val` itself was never touched by the clone,
// so a borrowed alias is left exactly as it was; only a genuinely fresh
// temporary this call site now owns gets freed.
void func cgThreadPostCleanup(e:Node, v:Val, desc:text) {
    // claude.md #202: a manually-managed payload was never cloned, so
    // there is no fresh temporary to give back -- `v` IS the payload
    // now, and releasing it here would drop the one shared reference
    // out from under it.
    if cgDescManual(desc) { return }
    text f = cgDescFty(desc)
    if f == 'text' {
        cgFreeTextTemp(e, v)
        return
    }
    // Deliberately NOT the text free above whenever the target type
    // differs from the source's: that helper's own text test is only
    // sound while the value is STILL text, which a coercion that
    // changes representation -- a text becoming a mixed enum's own box
    // -- breaks. Freeing the post-coercion value as text would free the
    // wrong allocation with the wrong function.
    if cgIsRefcounted(f) {
        if v.fresh || cgIsOwningRefcountedSource(e) {
            cgOut(`  call void ${cgReleaseFnFor(f, cgDescKey(desc))}(ptr ${v.v})`)
        }
    }
}

// A postMessage argument in the declared payload's own type. Only an
// enum needs anything: every other payload type is either already the
// value's own type or a handle the box clones as it is.
Val func cgCoerceForDesc(e:Node, v:Val, desc:text) {
    if cgDescFty(desc) == 'enum' && v.fty != 'enum' {
        return cgEnumCoerce(e, v, cgDescKey(desc))
    }
    return v
}

// The argument half both send forms share: emit it, check it against
// the declared payload type, and box it. Answers the box register, or
// '' if the walk got stuck.
text func cgThreadSendArg(args:arr[Node], desc:text, out:arr[Val]) {
    if args.length != 1 {
        cgUnported(`postMessage() with ${args.length} arguments`)
        return ''
    }
    text pfty = cgDescFty(desc)
    Val v0 = cgExpr(args[0])
    if CG_STUCK { return '' }
    Val v = cgCoerceForDesc(args[0], v0, desc)
    if CG_STUCK { return '' }
    if v.fty != pfty {
        cgUnported(`postMessage() of ${v.fty} where ${pfty} is declared`)
        return ''
    }
    // The PRE-coercion value is what the cleanup asks about, exactly as
    // the original's own spelling does.
    out.push(v0)
    return cgThreadBox(v.v, desc)
}

// claude.md #208: `postMessage(x)` with no receiver, from inside a
// thread body -- FROM this thread TO main. festina_thread_post_outbound
// sets the queued item's sender field from the handle it is called
// with, so there is no separate sender argument here.
void func cgBarePostMessage(args:arr[Node]) {
    cgBarePostMessageTxn(args, '0')
}

// The same send, carrying a real transaction id -- `.callback(fn)`
// wraps this exact call and needs the id it just registered to travel
// with the message. Factored out rather than duplicated so both forms
// share one implementation, which is the original's own arrangement.
void func cgBarePostMessageTxn(args:arr[Node], txn:text) {
    if CG_MAIN_MSG_IN == '' {
        cgUnported('postMessage() with no top-level on message')
        return
    }
    text pfty = cgDescFty(CG_MAIN_MSG_IN)
    if args.length != 1 {
        cgUnported(`postMessage() with ${args.length} arguments`)
        return
    }
    Val v0 = cgExpr(args[0])
    if CG_STUCK { return }
    Val v = cgCoerceForDesc(args[0], v0, CG_MAIN_MSG_IN)
    if CG_STUCK { return }
    if v.fty != pfty {
        cgUnported(`postMessage() of ${v.fty} where ${pfty} is declared`)
        return
    }
    // The handle is loaded BEFORE the box, which is the original's
    // order and not an accident: the two calls mint temps from the same
    // counter, so swapping them renumbers every value after this point.
    text handle = cgTmp()
    cgOut(`  ${handle} = load ptr, ptr ${CG_THREAD_HANDLE}`)
    text box = cgThreadBox(v.v, CG_MAIN_MSG_IN)
    cgOut(`  call void @festina_thread_post_outbound(ptr ${handle}, ptr ${box}, i64 ${txn})`)
    cgThreadPostCleanup(args[0], v0, CG_MAIN_MSG_IN)
}

// `NAME.postMessage(x)` -- legal from main, and from inside ANOTHER
// thread's body. The sender is the main singleton (claude.md #216: it
// is never null) when this call site is main's, or the calling thread's
// own handle when it is not.
// The send half alone, given a handle and a descriptor the caller has
// already resolved and a transaction id -- `.callback(fn)` resolves the
// target itself, before registering, so the two cannot simply share one
// whole function.
void func cgNamedPostMessageTxn(desc:text, handle:text, args:arr[Node], txn:text) {
    if desc == '' {
        cgUnported('postMessage() to something that declares no on message')
        return
    }
    arr[Val] got = []
    text box = cgThreadSendArg(args, desc, got)
    if CG_STUCK { return }
    text sender = cgTmp()
    if CG_THREAD_HANDLE != '' {
        cgOut(`  ${sender} = load ptr, ptr ${CG_THREAD_HANDLE}`)
    } else {
        cgOut(`  ${sender} = call ptr @festina_thread_get_main_handle()`)
    }
    cgOut(`  call void @festina_thread_post(ptr ${handle}, ptr ${sender}, ptr ${box}, i64 ${txn})`)
    cgThreadPostCleanup(args[0], got[0], desc)
}

// claude.md #209: resolving a `NAME`/`pool`/`pool[i]` receiver to the
// FestinaThreadHandle* it names, alongside that target's own inbound
// descriptor. Four answers rather than one, so they ride in globals --
// the handle, the descriptor, and (for an indexed pool only) the two
// labels that close the bounds check the caller must emit its actual
// operation inside of.
//
// An out-of-range pool index is a SILENT NO-OP, this language's own
// established "test, don't fail" convention: the handle is only ever
// loaded, and the operation only ever runs, inside the checked block.
text CG_TGT_HANDLE = ''
text CG_TGT_DESC = ''
text CG_TGT_END = ''
text CG_TGT_OOB = ''

void func cgThreadTargetHandle(rname:text, idx:Node) {
    CG_TGT_END = ''
    CG_TGT_OOB = ''
    if idx == null && CG_POOL_N[rname] != null {
        // claude.md #245: the bare pool form -- no index -- picks an
        // idle instance at runtime instead of naming one. The counter
        // only ever chooses where the scan STARTS, so an all-idle pool
        // spreads across instances rather than favouring index 0 on
        // every call. No bounds check: this form always has somewhere
        // to go.
        CG_TGT_DESC = CG_POOL_IN[rname]
        int n = CG_POOL_N[rname]
        text rrOld = cgTmp()
        cgOut(`  ${rrOld} = atomicrmw add ptr @__festina_thread_pool_${rname}_rr, i64 1 monotonic`)
        text start = cgTmp()
        cgOut(`  ${start} = urem i64 ${rrOld}, ${n}`)
        text h = cgTmp()
        cgOut(`  ${h} = call ptr @festina_thread_pool_select(ptr @__festina_thread_pool_${rname}_handles, i64 ${n}, i64 ${start})`)
        CG_TGT_HANDLE = h
        return
    }
    if idx != null {
        CG_TGT_DESC = CG_POOL_IN[rname]
        int n = CG_POOL_N[rname]
        Val iv = cgExprExpecting(idx, 'int', '')
        if CG_STUCK { return }
        text inRange = cgTmp()
        cgOut(`  ${inRange} = icmp ult i64 ${iv.v}, ${n}`)
        CG_TGT_OOB = CG_BLOCK
        text okL = cgLabel('pool.inrange')
        text endL = cgLabel('pool.end')
        cgOut(`  br i1 ${inRange}, label %${okL}, label %${endL}`)
        cgBlockLabel(okL)
        // The double indirection a pool costs: the `[N x ptr]` global
        // holds N compile-time handle-global ADDRESSES, so the GEP
        // picks the slot, the first load says which handle global that
        // slot names, and the second reads that instance's own actual
        // handle -- the value a singleton's single load reads directly.
        text slot = cgTmp()
        cgOut(`  ${slot} = getelementptr inbounds [${n} x ptr], ptr @__festina_thread_pool_${rname}_handles, i64 0, i64 ${iv.v}`)
        text hg = cgTmp()
        cgOut(`  ${hg} = load ptr, ptr ${slot}`)
        text h2 = cgTmp()
        cgOut(`  ${h2} = load ptr, ptr ${hg}`)
        CG_TGT_HANDLE = h2
        CG_TGT_END = endL
        return
    }
    CG_TGT_DESC = CG_TH_IN[rname]
    text h3 = cgTmp()
    cgOut(`  ${h3} = load ptr, ptr @__festina_thread_${rname}_handle`)
    CG_TGT_HANDLE = h3
}

// The five things a thread or pool instance answers to. Each runs
// inside whatever bounds check the receiver opened, and closing that
// check is this function's own job rather than the caller's.
Val func cgThreadMethod(e:Node, callee:Node, recv:Node, idx:Node) {
    Val none
    text prop = rawText(callee, 'prop')
    text rname = rawText(recv, 'name')
    arr[Node] args = listOf(e, 'args')
    if prop != 'postMessage' && prop != 'kill' && prop != 'live'
            && prop != 'isAlive' && prop != 'drain' && prop != 'giveRequest' {
        cgUnported(`.${prop}() on a thread`)
        return none
    }
    cgThreadTargetHandle(rname, idx)
    if CG_STUCK { return none }
    text handle = CG_TGT_HANDLE
    text endL = CG_TGT_END
    text oob = CG_TGT_OOB
    if prop == 'postMessage' {
        cgNamedPostMessageTxn(CG_TGT_DESC, handle, args, '0')
        if CG_STUCK { return none }
        cgThreadCloseBounds(endL)
        return cgVal('0', 'void', 'void')
    }
    // claude.md #213: `NAME.giveRequest(req)` -- hand a live, not yet
    // answered connection to another thread, which then owns it
    // outright.
    //
    // The argument is a bare pointer: semantic analysis has already
    // proved it manually-managed, so it is never cloned, never boxed
    // and never retained, and there is nothing here to clean up
    // afterwards. The detach resolves the connection, checks it is
    // still plain, live, unanswered and un-upgraded, and hands back a
    // heap copy owning every field including the file descriptor -- or
    // null, which is a SILENT no-op, the same "test, do not fail"
    // convention every other thread operation follows.
    if prop == 'giveRequest' {
        if args.length != 1 {
            cgUnported(`.giveRequest() with ${args.length} arguments`)
            return none
        }
        CG_USES_HTTP = true
        Val gv = cgExpr(args[0])
        if CG_STUCK { return none }
        text det = cgTmp()
        cgOut(`  ${det} = call ptr @festina_conn_detach(ptr ${gv.v})`)
        text isNullG = cgTmp()
        cgOut(`  ${isNullG} = icmp eq ptr ${det}, null`)
        text okL = cgLabel('giverequest.ok')
        text skipL = cgLabel('giverequest.skip')
        cgOut(`  br i1 ${isNullG}, label %${skipL}, label %${okL}`)
        cgBlockLabel(okL)
        cgOut(`  call void @festina_thread_give_request(ptr ${handle}, ptr ${det}, ptr ${gv.v})`)
        cgOut(`  br label %${skipL}`)
        cgBlockLabel(skipL)
        cgThreadCloseBounds(endL)
        return cgVal('0', 'void', 'void')
    }
    if prop == 'kill' {
        cgOut(`  call void @festina_thread_kill(ptr ${handle})`)
        cgThreadCloseBounds(endL)
        return cgVal('0', 'void', 'void')
    }
    if prop == 'drain' {
        // claude.md #231: blocks the calling thread until this
        // target's own inbound queue is empty.
        cgOut(`  call void @festina_thread_wait_drained(ptr ${handle})`)
        cgThreadCloseBounds(endL)
        return cgVal('0', 'void', 'void')
    }
    if prop == 'live' {
        // The callback's own LLVM signature is already void(i8), which
        // is exactly what the runtime's parameter expects -- no
        // trampoline needed, unlike a reply callback, which has to
        // decode an opaque payload first.
        if args.length != 1 {
            cgUnported(`.live() with ${args.length} arguments`)
            return none
        }
        Val cb = cgExpr(args[0])
        if CG_STUCK { return none }
        cgOut(`  call void @festina_thread_live(ptr ${handle}, ptr ${cb.v})`)
        cgThreadCloseBounds(endL)
        return cgVal('0', 'void', 'void')
    }
    text out = cgTmp()
    cgOut(`  ${out} = call i8 @festina_thread_is_alive(ptr ${handle})`)
    if endL == '' { return cgVal(out, 'i8', 'bool') }
    // The one method that answers a VALUE, so an out-of-range index
    // cannot simply skip: the two paths have to meet in a phi, and an
    // instance that does not exist is not alive.
    text pred = CG_BLOCK
    cgOut(`  br label %${endL}`)
    cgBlockLabel(endL)
    text phi = cgTmp()
    cgOut(`  ${phi} = phi i8 [ ${out}, %${pred} ], [ 0, %${oob} ]`)
    return cgVal(phi, 'i8', 'bool')
}

void func cgThreadCloseBounds(endL:text) {
    if endL == '' { return }
    cgOut(`  br label %${endL}`)
    cgBlockLabel(endL)
}

// A descriptor built from an fty this port already spells, for the one
// place a reply type is read off a function's parameter list rather
// than off a resolved type node.
text func cgThreadDescOfFty(fty:text) {
    if fty == 'int' || fty == 'float' || fty == 'bool' || fty == 'text' {
        return `${fty}||a`
    }
    return ''
}

// Is this callee the `postMessage` half of a send -- bare, or named?
bool func cgIsPostMessageCallee(c:Node) {
    if c == null { return false }
    if c.kind == 'Identifier' { return rawText(c, 'name') == 'postMessage' }
    if c.kind != 'Member' { return false }
    if fieldOf(c, 'computed').raw == 'true' { return false }
    return rawText(c, 'prop') == 'postMessage'
}

// claude.md #217: every `....postMessage(x).callback(fn)` in the
// program, walked once before any body is emitted, recording the type
// each target replies with. See CG_TH_REPLY's own comment for why the
// callback side is what this reads rather than the `.reply()` side.
//
// A generic walk over every node's fields rather than a per-statement
// case list, so a send nested somewhere this port has not thought about
// is still found.
void func cgDiscoverReplyTypes(n:Node) {
    if n == null { return }
    if n.kind == 'Call' {
        Node cb = childOf(n, 'callee')
        if cb != null && cb.kind == 'Member' && fieldOf(cb, 'computed').raw != 'true' {
            if rawText(cb, 'prop') == 'callback' {
                Node inner = childOf(cb, 'obj')
                if inner != null && inner.kind == 'Call' {
                    if cgIsPostMessageCallee(childOf(inner, 'callee')) {
                        arr[Node] cargs = listOf(n, 'args')
                        if cargs.length == 1 && cargs[0].kind == 'Identifier' {
                            text fn = rawText(cargs[0], 'name')
                            if FN_PARAMS[fn] != null {
                                text desc = cgThreadDescOfFty(FN_PARAMS[fn].split('|')[0])
                                Node pmc = childOf(inner, 'callee')
                                if pmc.kind == 'Identifier' {
                                    CG_MAIN_REPLY = desc
                                } else {
                                    Node recv = childOf(pmc, 'obj')
                                    if recv != null && recv.kind == 'Identifier' {
                                        CG_TH_REPLY[rawText(recv, 'name')] = desc
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    int i = 0
    while i < n.fields.length {
        Field f = n.fields[i]
        if f.tag == 'node' {
            cgDiscoverReplyTypes(f.node)
        } else if f.tag == 'list' {
            int j = 0
            while j < f.list.length {
                cgDiscoverReplyTypes(f.list[j])
                j++
            }
        }
        i++
    }
}

// The bridge between festina_thread_reply's fixed C dispatch shape -- a
// REPLY-kind message looked up by txn id -- and the user's own
// `.callback(fn)`, whose LLVM signature depends on the target's reply
// type. Unbox the payload exactly as an on_message adapter does, call
// `fn` with it, then release the box: nothing else ever frees a REPLY
// payload, unlike an ordinary message's, which the runtime balances
// itself after on_message returns.
text func cgReplyTrampoline(desc:text) {
    if CG_REPLY_TRAMP[desc] != null { return CG_REPLY_TRAMP[desc] }
    text name = `@__festina_replytrampoline_${cgUid()}`
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] tr = []
    CUR = tr
    cgOut(`define void ${name}(ptr %payload, ptr %user_fn) {`)
    // A literal `entry:` rather than cgBlockLabel's numbered one: the
    // original writes this trampoline's own prologue by hand, and a
    // label taken from the shared counter here would renumber every
    // block after it.
    cgOut('entry:')
    cgThreadUnboxInto('%payload', desc, '%val')
    cgOut(`  call void %user_fn(${cgLtyOf(cgDescFty(desc))} %val)`)
    cgOut(`  call void ${cgThreadReleaseFn(desc)}(ptr %payload)`)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(tr)
    CG_REPLY_TRAMP[desc] = name
    return name
}

// claude.md #217: `t.reply(response)` -- the answer to the message
// currently being handled. `self_handle` names where the reply is
// coming FROM (the runtime needs it only to route a reply-to-main
// through the calling thread's own outbound queue); the receiver names
// where it is going. It does not touch on_message at all: a reply is a
// separate dispatch path with its own kind of queued message.
void func cgThreadReply(recv:Node, args:arr[Node]) {
    text desc = CG_MAIN_REPLY
    if CG_THREAD_NAME != '' { desc = CG_TH_REPLY[CG_THREAD_NAME] }
    if desc == null { desc = '' }
    if desc == '' {
        cgUnported('.reply() with no callback anywhere to name its type')
        return
    }
    if args.length != 1 {
        cgUnported(`.reply() with ${args.length} arguments`)
        return
    }
    Val dest = cgExpr(recv)
    if CG_STUCK { return }
    if dest.fty != 'thread' {
        cgUnported(`.reply() on ${dest.fty}`)
        return
    }
    text rfty = cgDescFty(desc)
    Val v = cgExpr(args[0])
    if CG_STUCK { return }
    if v.fty != rfty {
        cgUnported(`.reply() of ${v.fty} where ${rfty} is declared`)
        return
    }
    text box = cgThreadBox(v.v, desc)
    text selfH = cgTmp()
    if CG_THREAD_HANDLE != '' {
        cgOut(`  ${selfH} = load ptr, ptr ${CG_THREAD_HANDLE}`)
    } else {
        cgOut(`  ${selfH} = call ptr @festina_thread_get_main_handle()`)
    }
    // claude.md #218: the release function travels WITH the reply,
    // because the receiving side cannot name the sender's own reply
    // type -- and this payload may well have nothing to dispatch to
    // (replied twice for one message, or still queued when its target
    // is killed), in which case that is the only thing that can free
    // it.
    cgOut(`  call void @festina_thread_reply(ptr ${selfH}, ptr ${dest.v}, ptr ${box}, ptr ${cgThreadReleaseFn(desc)})`)
    cgThreadPostCleanup(args[0], v, desc)
}

// claude.md #217/#222: `....postMessage(x).callback(fn)` -- one unit,
// not a send followed by a method call on its result. `fn` is
// registered on the SENDING handle's own pending list under a freshly
// minted txn id, and only then is the send emitted, carrying that id
// instead of the default 0; the dispatch loop on the receiving end
// makes it that thread's ambient "currently replying to" state while
// on_message runs, which is what a `t.reply(...)` made during that
// dispatch satisfies.
//
// Registration and send are emitted TOGETHER, never registration
// first: a send that does not happen would leave a pending callback
// that can never fire sitting on the sender's list forever.
void func cgPostMessageCallback(e:Node, callee:Node) {
    Node inner = childOf(callee, 'obj')
    Node pmc = childOf(inner, 'callee')
    arr[Node] pmArgs = listOf(inner, 'args')
    arr[Node] cbArgs = listOf(e, 'args')
    if cbArgs.length != 1 || cbArgs[0].kind != 'Identifier' {
        cgUnported('.callback() with something other than a declared function')
        return
    }
    bool bare = pmc.kind == 'Identifier'
    text tname = ''
    Node pidx = null
    if bare == false {
        // claude.md #209: the same `pool[i]` peel the plain send does,
        // repeated here because the combined pattern resolves its own
        // target rather than reusing a send that already did.
        Node recv = childOf(pmc, 'obj')
        if recv != null && recv.kind == 'Member' && fieldOf(recv, 'computed').raw == 'true' {
            pidx = childOf(recv, 'prop')
            recv = childOf(recv, 'obj')
        }
        if recv == null || recv.kind != 'Identifier' {
            cgUnported('.callback() on a send through an unnamed receiver')
            return
        }
        tname = rawText(recv, 'name')
        if CG_TH_DECL[tname] == null && CG_POOL_N[tname] == null {
            cgUnported('.callback() on a send to something other than a declared thread')
            return
        }
    }
    text desc = CG_MAIN_REPLY
    if bare == false {
        desc = CG_TH_REPLY[tname]
        if desc == null { desc = '' }
    }
    if desc == '' {
        cgUnported('.callback() whose target has no reply type')
        return
    }
    // Generated BEFORE the target handle is resolved, which is the
    // original's order and observable: the trampoline takes a uid from
    // the same counter every alloca slot does.
    text tramp = cgReplyTrampoline(desc)
    text handle = ''
    text sendDesc = ''
    text endL = ''
    if bare == false {
        cgThreadTargetHandle(tname, pidx)
        if CG_STUCK { return }
        handle = CG_TGT_HANDLE
        sendDesc = CG_TGT_DESC
        endL = CG_TGT_END
    }
    // Registration and send are emitted TOGETHER, and for a pool that
    // means INSIDE the bounds-checked block: registering ahead of it
    // would leave an out-of-range send with a pending callback whose
    // message never happened, so `fn` could never fire and its slot
    // would sit on the sender's list forever.
    Val fn = cgExpr(cbArgs[0])
    if CG_STUCK { return }
    text txn = cgTmp()
    cgOut(`  ${txn} = call i64 @festina_thread_alloc_txn_id()`)
    text selfH = cgTmp()
    if CG_THREAD_HANDLE != '' {
        cgOut(`  ${selfH} = load ptr, ptr ${CG_THREAD_HANDLE}`)
    } else {
        cgOut(`  ${selfH} = call ptr @festina_thread_get_main_handle()`)
    }
    // claude.md #222: the last argument is `dispatch_on_main`, known
    // from this call site's own shape alone -- the bare form always
    // targets main, so its reply has to be marshaled onto main's OS
    // thread rather than firing on whichever thread made the send.
    text onMain = '0'
    if bare { onMain = '1' }
    cgOut(`  call void @festina_thread_register_callback(ptr ${selfH}, i64 ${txn}, ptr ${tramp}, ptr ${fn.v}, i8 ${onMain})`)
    if bare {
        CG_USES_ASYNC_IO = true
        cgBarePostMessageTxn(pmArgs, txn)
    } else {
        cgNamedPostMessageTxn(sendDesc, handle, pmArgs, txn)
        if CG_STUCK { return }
        cgThreadCloseBounds(endL)
    }
}

// The `on message` parameter type a thread declares, as a descriptor --
// '' for a thread that declares no handler at all.
text func cgThreadInboundDesc(d:Node) {
    arr[Node] stmts = cgBlockStmts(childOf(d, 'body'))
    int i = 0
    while i < stmts.length {
        if stmts[i].kind == 'EventHandler' {
            if rawText(stmts[i], 'name') == 'message' {
                arr[Node] ps = listOf(stmts[i], 'params')
                if ps.length != 2 { return '' }
                return cgThreadDesc(resolveTypeField(ps[1], 'type_expr'),
                                    fieldOf(ps[1], 'manually_managed').raw == 'true')
            }
        }
        i++
    }
    return ''
}

// A thread's private state storage, emitted in the SAME pass and the
// same source order every other global's is -- the original registers
// these into its one global scope as it walks the declaration, so they
// interleave with top-level declarations rather than forming a section
// of their own.
void func cgThreadStateGlobals(d:Node, tname:text) {
    arr[Node] stmts = cgBlockStmts(childOf(d, 'body'))
    int i = 0
    while i < stmts.length {
        Node s = stmts[i]
        if s.kind == 'VarDecl' {
            text vn = rawText(s, 'name')
            text sym = `__festina_thread_${tname}_state_${vn}`
            text gf = cgDeclFty(s)
            if gf == '' {
                cgUnported('thread state of a non-scalar type')
                return
            }
            text gl = cgLtyOf(gf)
            text gz = cgZeroFor(gl)
            if gf == 'color' { gz = cgNullValue('color') }
            cgEmit(`@${sym} = global ${gl} ${gz}`)
            if gf == 'text' {
                cgEmit(`@${sym}.ap = global ptr null`)
                cgEmit(`@${sym}.aplen = global i64 0`)
            }
            G_SLOT[sym] = `@${sym}`
            G_FTY[sym] = gf
            if gf == 'func' { G_ETY[sym] = cgFuncSig(resolveTypeField(s, 'type_expr')) }
        }
        i++
    }
}

// The same names, made visible under their PLAIN spelling for the
// duration of this thread's own bodies.
// `DatabaseURL = '<path>'` -- the path, or '' for any other statement.
// A literal only: this compiler has to know the path at the point it
// generates the thread's own open call, and there is no expression to
// evaluate on the way there.
text func cgThreadDbUrl(s:Node) {
    Node ex = childOf(s, 'expr')
    if ex == null || ex.kind != 'Assign' { return '' }
    Node tg = childOf(ex, 'target')
    if tg == null || tg.kind != 'Identifier' { return '' }
    if rawText(tg, 'name') != 'DatabaseURL' { return '' }
    Node v = childOf(ex, 'value')
    if v == null || v.kind != 'StringLit' { return '' }
    return rawText(v, 'value')
}

// This thread's own sqlite handle, opened HERE -- once, on this
// thread's own OS thread, before everything else in the adapter, state
// initializers included, on the chance one of them queries it. Every
// declared table is synced through it whether or not this thread ever
// touches that table: the alternative is tracking which queries reach
// which table, and festina_sync_table does nothing to a table already
// shaped right. The row decoders are deliberately NOT re-registered --
// main's prologue did that before any thread was spawned.
// claude.md #212: this thread's own connection handlers, registered
// into the HTTP runtime's per-thread slots FROM this thread -- they are
// thread-local there, so main's registration does not reach here and
// this one does not reach main. First thing the adapter does, before
// even the database: nothing can accept a connection until this
// thread's own loop starts, but the ordering costs nothing and the
// original's is what the counters record.
void func cgThreadHttpRegister(tname:text) {
    if CG_TH_HTTP_NAMES[tname] == null { return }
    if CG_TH_HTTP_NAMES[tname] == '' { return }
    int i = 0
    while i < HTTP_EVENT_ORDER.length {
        text hn = HTTP_EVENT_ORDER[i]
        arr[text] declared = CG_TH_HTTP_NAMES[tname].split('|')
        int j = 0
        while j < declared.length {
            if declared[j] == hn {
                cgOut(`  call void @${HTTP_EVENT_REG[hn]}(ptr @__festina_thread_${tname}_on_${hn})`)
            }
            j++
        }
        i++
    }
}

void func cgThreadDbOpen(tname:text) {
    if CG_TH_DB[tname] == null { return }
    text url = cgStringConst(CG_TH_DB[tname])
    text db = cgTmp()
    cgOut(`  ${db} = call ptr @festina_db_open(ptr ${url})`)
    cgOut(`  store ptr ${db}, ptr @__festina_thread_${tname}_db`)
    int ti = 0
    while ti < TBL_ORDER.length {
        text tn = TBL_ORDER[ti]
        cgTableArrays(tn)
        cgOut(`  call void @festina_sync_table(ptr ${db}, ptr ${cgStringConst(tn)}, ptr @${tn}.cols, ptr @${tn}.types, i32 ${TBL_NCOLS[tn]})`)
        ti++
    }
}

// claude.md #207: the zero-argument closure the runtime calls as this
// thread's worker stops -- an explicit `.kill()` and process teardown
// alike. It exists because the handle only comes into being long after
// the runtime registers the hook, so there is nothing to hand over at
// registration time except a function that can go and read it.
//
// festina_thread_db_close, not festina_db_close: the process-shutdown
// one would take down every other thread's still-live cached
// statements with it.
text func cgThreadDbCloseTrampoline(tname:text) {
    text sym = `@__festina_thread_${tname}_db_close_trampoline`
    arr[text] saved = CUR
    text savedBlock = CG_BLOCK
    arr[text] gen = []
    CUR = gen
    cgOut(`define void ${sym}() {`)
    cgBlockLabel('entry')
    text db = cgTmp()
    cgOut(`  ${db} = load ptr, ptr @__festina_thread_${tname}_db`)
    cgOut(`  call void @festina_thread_db_close(ptr ${db})`)
    cgOut(`  store ptr null, ptr @__festina_thread_${tname}_db`)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    CUR = saved
    CG_BLOCK = savedBlock
    cgEmitGenerated(gen)
    return sym
}

void func cgThreadScopeOn(d:Node, tname:text) {
    CG_CUR_DB = '@__festina_db'
    if CG_TH_DB[tname] != null {
        CG_CUR_DB = `@__festina_thread_${tname}_db`
    }
    map[text] slot = {}
    map[text] fty = {}
    map[text] ety = {}
    map[text] sname = {}
    T_SLOT = slot
    T_FTY = fty
    T_ETY = ety
    T_SNAME = sname
    arr[Node] stmts = cgBlockStmts(childOf(d, 'body'))
    int i = 0
    while i < stmts.length {
        if stmts[i].kind == 'VarDecl' {
            text vn = rawText(stmts[i], 'name')
            text sym = `__festina_thread_${tname}_state_${vn}`
            if G_SLOT[sym] != null {
                T_SLOT[vn] = G_SLOT[sym]
                T_FTY[vn] = G_FTY[sym]
                if G_ETY[sym] != null { T_ETY[vn] = G_ETY[sym] }
                if G_SNAME[sym] != null { T_SNAME[vn] = G_SNAME[sym] }
            }
        }
        i++
    }
}

void func cgThreadScopeOff() {
    CG_CUR_DB = '@__festina_db'
    CG_TH_FN_PREFIX = ''
    map[text] slot = {}
    map[text] fty = {}
    map[text] ety = {}
    map[text] sname = {}
    T_SLOT = slot
    T_FTY = fty
    T_ETY = ety
    T_SNAME = sname
}

// The state initializers, run once at the top of on_load. This is the
// same "a declaration with an initializer is just another point the
// value changes" treatment an ordinary global's own init already gets,
// only placed on this thread's OS thread instead of main's.
void func cgThreadStateInits(d:Node, tname:text) {
    arr[Node] stmts = cgBlockStmts(childOf(d, 'body'))
    int i = 0
    while i < stmts.length {
        Node s = stmts[i]
        if s.kind == 'VarDecl' {
            Node init = childOf(s, 'init')
            if init != null {
                text vn = rawText(s, 'name')
                text ref = `@__festina_thread_${tname}_state_${vn}`
                text fty = cgDeclFty(s)
                if fty == 'text' {
                    // A text state variable's own store goes through
                    // the global retain/release path rather than a
                    // plain store, and that path is not yet reached
                    // from here. Refused rather than guessed at.
                    cgUnported('thread state of type text with an initializer')
                    return
                }
                Val v = cgExprExpecting(init, fty, '')
                if CG_STUCK { return }
                if v.fty != fty {
                    cgUnported(`initializer of type ${v.fty} for ${fty}`)
                    return
                }
                cgOut(`  store ${cgLtyOf(fty)} ${v.v}, ptr ${ref}`)
            }
        }
        i++
    }
}

// The prologue cgFunc runs right after the entry label. Reached only
// for a thread adapter or main's own `on message`; `pnames` is that
// body's own parameter names, which is all an unboxing step needs.
void func cgAdapterPrologue(kind:text, pnames:arr[text]) {
    Node d = CG_FN_PRE_DECL
    if kind == 'load' {
        cgThreadHttpRegister(CG_FN_PRE_NAME)
        cgThreadDbOpen(CG_FN_PRE_NAME)
        cgThreadStateInits(d, CG_FN_PRE_NAME)
        // The context is set only AFTER the initializers, which is the
        // original's placement: a bare postMessage(x) inside one of
        // them has no thread to send from.
        CG_THREAD_HANDLE = `@__festina_thread_${CG_FN_PRE_NAME}_handle`
        CG_THREAD_NAME = CG_FN_PRE_NAME
        return
    }
    if kind == 'exit' {
        CG_THREAD_HANDLE = `@__festina_thread_${CG_FN_PRE_NAME}_handle`
        CG_THREAD_NAME = CG_FN_PRE_NAME
        return
    }
    // Both `on message` shapes, thread-side and main-side. `%sender` is
    // already the bare `ptr` a thread value is, so it needs no unboxing
    // at all -- only a no-op alias under the register name the ordinary
    // parameter binding expects.
    text desc = CG_MAIN_MSG_IN
    if CG_FN_PRE_NAME != '' { desc = CG_TH_IN[CG_FN_PRE_NAME] }
    cgOut(`  %arg.${pnames[0]} = getelementptr i8, ptr %sender, i64 0`)
    cgThreadUnboxInto('%payload', desc, `%arg.${pnames[1]}`)
    // Only a THREAD's own on_message gets a thread context. Main's is
    // the same shape and the same unboxing, but it runs on main's own
    // OS thread: a bare postMessage(x) is illegal from inside it, and
    // a `t.reply(x)` there answers as main rather than as a worker.
    if kind == 'message' && CG_FN_PRE_NAME != '' {
        CG_THREAD_HANDLE = `@__festina_thread_${CG_FN_PRE_NAME}_handle`
        CG_THREAD_NAME = CG_FN_PRE_NAME
    }
}

// An adapter the program never declared a handler for. A real,
// never-called function rather than a null pointer, which is what lets
// the C runtime read all three unconditionally.
void func cgThreadStubAdapter(symbol:text, params:text) {
    arr[text] stub = []
    CUR = stub
    cgOut(`define void ${symbol}(${params}) {`)
    cgBlockLabel(cgLabel('entry'))
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    int i = 0
    while i < stub.length {
        CG_FUNCS.push(stub[i])
        i++
    }
}

// The declaration itself.
void func cgThreadDecl(d:Node) {
    if fieldOf(d, 'pool_size').raw != 'null' {
        cgThreadPoolDecl(d)
        return
    }
    cgThreadDeclNamed(d, rawText(d, 'name'))
}

// The instance count a pool declares, or 0 for an ordinary thread. An
// empty `[]` asks the COMPILER to size the pool from its own machine's
// CPU count, which makes the answer a property of where the compiler
// ran -- the original resolves that during semantic analysis and this
// port's analyzer does not, so it is refused by name rather than
// guessed at with a different number.
int func cgPoolSize(d:Node) {
    text raw = fieldOf(d, 'pool_size').raw
    if raw == 'null' { return 0 }
    if raw == '"auto"' {
        cgUnported('an auto-sized thread pool')
        return 0
    }
    return raw.toInt()
}

// A pool's private state storage: N independent copies, in instance
// order, exactly as N separate declarations would have produced.
void func cgThreadPoolStateGlobals(d:Node) {
    int n = cgPoolSize(d)
    if CG_STUCK { return }
    if n == 0 {
        cgThreadStateGlobals(d, rawText(d, 'name'))
        return
    }
    text base = rawText(d, 'name')
    int i = 0
    while i < n {
        cgThreadStateGlobals(d, `${base}$${i}`)
        i++
    }
}

// The pool itself: N ordinary thread declarations under mangled names,
// plus the two globals a pool needs that a singleton does not.
void func cgThreadPoolDecl(d:Node) {
    int n = cgPoolSize(d)
    if CG_STUCK { return }
    text base = rawText(d, 'name')
    int i = 0
    while i < n {
        cgThreadDeclNamed(d, `${base}$${i}`)
        if CG_STUCK { return }
        i++
    }
    // A genuinely CONSTANT `[N x ptr]` whose elements are the
    // compile-time ADDRESSES of the N instances' own handle globals --
    // each of those still an ordinary `global ptr null` filled in by
    // the startup loop, completely unaware anything pool-shaped is
    // going on. Indexing this at a RUNTIME index is what saves an
    // emitted N-way branch at every call site.
    text elems = ''
    int j = 0
    while j < n {
        if j > 0 { elems = elems + ', ' }
        elems = elems + `ptr @__festina_thread_${base}$${j}_handle`
        j++
    }
    CG_EXTRA.push(`@__festina_thread_pool_${base}_handles = global [${n} x ptr] [${elems}]`)
    // claude.md #245: one round-robin counter per pool, never shared
    // between pools -- unrelated pools' call volumes have nothing to
    // do with each other.
    CG_EXTRA.push(`@__festina_thread_pool_${base}_rr = global i64 0`)
    CG_POOL_N[base] = n
    CG_POOL_IN[base] = cgThreadInboundDesc(d)
}

// The same declaration under an explicit name. A pool is N independent
// instances of the identical body, so it is emitted as N ordinary
// thread declarations under mangled names -- every global and symbol
// derived from the name comes out correctly namespaced per instance
// with no other change anywhere, which is the whole reason the name is
// a parameter here rather than read back off the node.
void func cgThreadDeclNamed(d:Node, tname:text) {
    arr[Node] stmts = cgBlockStmts(childOf(d, 'body'))
    Node onLoad = null
    Node onMessage = null
    Node onExit = null
    text dbUrl = ''
    arr[Node] privFns = []
    arr[text] httpNames = []
    arr[Node] httpDecls = []
    int i = 0
    while i < stmts.length {
        Node s = stmts[i]
        if s.kind == 'VarDecl' {
            // Storage already emitted in the globals pass.
        } else if s.kind == 'EventHandler' {
            text hn = rawText(s, 'name')
            if hn == 'load' { onLoad = s }
            else if hn == 'message' { onMessage = s }
            else if hn == 'exit' { onExit = s }
            else if HTTP_EVENT_REG[hn] != null {
                // claude.md #212: one of the four connection handlers,
                // on this thread's own OS thread. Collected here and
                // emitted below, before the three adapters, because
                // on_load's own prologue needs their symbols.
                httpNames.push(hn)
                httpDecls.push(s)
            }
            else {
                cgUnported(`on ${hn} inside a thread`)
                return
            }
        } else if s.kind == 'FuncDecl' {
            privFns.push(s)
        } else if s.kind == 'ExprStmt' {
            // claude.md #199: the one non-declaration statement a
            // thread body may hold. semantic.f has already checked the
            // shape and that the value is a literal -- anything else
            // here never reaches codegen -- so the only question left
            // is which path it names.
            text url = cgThreadDbUrl(s)
            if url == '' {
                cgUnported('ExprStmt inside a thread')
                return
            }
            dbUrl = url
        } else {
            cgUnported(`${s.kind} inside a thread`)
            return
        }
        i++
    }

    CG_USES_THREADS = true
    CG_EXTRA.push(`@__festina_thread_${tname}_handle = global ptr null`)
    if dbUrl != '' {
        CG_TH_DB[tname] = dbUrl
        CG_EXTRA.push(`@__festina_thread_${tname}_db = global ptr null`)
    }
    text inDesc = ''
    if onMessage != null {
        arr[Node] ps = listOf(onMessage, 'params')
        if ps.length != 2 {
            cgUnported('an on message handler without both parameters')
            return
        }
        inDesc = cgThreadDesc(resolveTypeField(ps[1], 'type_expr'),
                              fieldOf(ps[1], 'manually_managed').raw == 'true')
        if inDesc == '' {
            cgUnported('an on message parameter this port cannot clone')
            return
        }
    }
    CG_THREADS.push(tname)
    CG_TH_IN[tname] = inDesc
    CG_TH_DECL[tname] = 1

    cgThreadScopeOn(d, tname)
    // claude.md #210: the private functions -- every signature
    // registered BEFORE any body is emitted, so a handler or another
    // private function may call one declared further down the body.
    // Then the bodies, still before the three adapters: the original
    // emits them in that order, and the shared counters make it
    // visible.
    text fnPrefix = `__festina_thread_${tname}_func_`
    int pf = 0
    while pf < privFns.length {
        CG_FN_KEY = `${fnPrefix}${rawText(privFns[pf], 'name')}`
        CG_TH_FN[CG_FN_KEY] = 1
        cgRegisterFuncSignatureAs(privFns[pf], CG_FN_KEY)
        CG_FN_KEY = ''
        pf++
    }
    CG_TH_FN_PREFIX = fnPrefix
    int pe = 0
    while pe < privFns.length {
        text mangled = `${fnPrefix}${rawText(privFns[pe], 'name')}`
        CG_FN_SYMBOL = `@${mangled}`
        CG_FN_KEY = mangled
        // A private function runs ON this thread, so a bare
        // postMessage(x) inside one is as legal as it is in a handler.
        CG_THREAD_HANDLE = `@__festina_thread_${tname}_handle`
        CG_THREAD_NAME = tname
        cgFunc(privFns[pe])
        CG_THREAD_HANDLE = ''
        CG_THREAD_NAME = ''
        if CG_STUCK { return }
        pe++
    }
    // claude.md #212: the connection handlers, before the three
    // adapters -- on_load's own prologue registers them and needs their
    // symbols. Structurally an ordinary void function taking plain
    // parameters: these fire from the HTTP runtime's own dispatch
    // calling straight in, with no queue payload to unbox.
    int hq = 0
    while hq < httpDecls.length {
        CG_TH_HTTP[tname] = 1
        CG_USES_HTTP = true
        CG_FN_SYMBOL = `@__festina_thread_${tname}_on_${httpNames[hq]}`
        CG_FN_RET = 'void'
        CG_THREAD_HANDLE = `@__festina_thread_${tname}_handle`
        CG_THREAD_NAME = tname
        cgFunc(httpDecls[hq])
        CG_THREAD_HANDLE = ''
        CG_THREAD_NAME = ''
        if CG_STUCK { return }
        hq++
    }
    CG_TH_HTTP_NAMES[tname] = httpNames.join('|')

    // on_load first: the original emits the three in this order, and
    // the shared counters make that order visible.
    CG_FN_SYMBOL = `@__festina_thread_${tname}_on_load`
    CG_FN_RET = 'void'
    CG_FN_PRE = 'load'
    CG_FN_PRE_NAME = tname
    CG_FN_PRE_DECL = d
    if onLoad != null {
        cgFunc(onLoad)
    } else {
        // No handler of its own -- but the state initializers still
        // have to run somewhere, and this adapter is where. Emitted
        // directly rather than through cgFunc, because with no body to
        // bind there is no parameter list and no escape analysis for
        // cgFunc to do: entry label, the initializers, `ret void`.
        CG_FN_SYMBOL = ''
        CG_FN_RET = ''
        CG_FN_PRE = ''
        cgThreadLoadStub(d, tname)
    }
    CG_THREAD_HANDLE = ''
    CG_THREAD_NAME = ''

    if onMessage != null {
        CG_FN_SYMBOL = `@__festina_thread_${tname}_on_message`
        CG_FN_RET = 'void'
        CG_FN_PRE = 'message'
        CG_FN_PRE_NAME = tname
        CG_FN_PRE_DECL = d
        CG_FN_SIG = 'ptr %sender, ptr %payload'
        cgFunc(onMessage)
        CG_THREAD_HANDLE = ''
        CG_THREAD_NAME = ''
    } else {
        cgThreadStubAdapter(`@__festina_thread_${tname}_on_message`,
                            'ptr %sender, ptr %payload')
    }

    if onExit != null {
        CG_FN_SYMBOL = `@__festina_thread_${tname}_on_exit`
        CG_FN_RET = 'void'
        CG_FN_PRE = 'exit'
        CG_FN_PRE_NAME = tname
        CG_FN_PRE_DECL = d
        cgFunc(onExit)
        CG_THREAD_HANDLE = ''
        CG_THREAD_NAME = ''
    } else {
        cgThreadStubAdapter(`@__festina_thread_${tname}_on_exit`, 'i64 %arg.code')
    }
    cgThreadScopeOff()
}

// The on_load adapter for a thread that declared no `on load()` of its
// own: still a real function, because the state initializers run in it.
void func cgThreadLoadStub(d:Node, tname:text) {
    arr[text] stub = []
    CUR = stub
    CG_IN_FUNC = true
    arr[text] freshLive = []
    arr[int] freshFrames = []
    arr[text] freshParams = []
    CG_LIVE = freshLive
    CG_FRAME = freshFrames
    CG_PARAM_LIVE = freshParams
    cgOut(`define void @__festina_thread_${tname}_on_load() {`)
    cgBlockLabel(cgLabel('entry'))
    cgThreadHttpRegister(tname)
    cgThreadDbOpen(tname)
    cgThreadStateInits(d, tname)
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    int i = 0
    while i < stub.length {
        CG_FUNCS.push(stub[i])
        i++
    }
    CG_IN_FUNC = false
}

// claude.md #208: the ONE top-level `on message(worker:thread, msg:T)`
// -- every message sent to main, from any thread. The same unboxing an
// adapter gets, but on MAIN's own OS thread, so its body resolves
// through the ordinary globals and there is no thread context to set:
// a bare postMessage(x) is illegal from inside it, exactly as it is
// anywhere else outside a thread body.
void func cgMainOnMessage(d:Node) {
    arr[Node] ps = listOf(d, 'params')
    if ps.length != 2 {
        cgUnported('an on message handler without both parameters')
        return
    }
    text desc = cgThreadDesc(resolveTypeField(ps[1], 'type_expr'),
                             fieldOf(ps[1], 'manually_managed').raw == 'true')
    if desc == '' {
        cgUnported('an on message parameter this port cannot clone')
        return
    }
    CG_MAIN_MSG_IN = desc
    CG_FN_SYMBOL = '@__festina_on_message'
    CG_FN_RET = 'void'
    CG_FN_PRE = 'message'
    CG_FN_PRE_NAME = ''
    CG_FN_PRE_DECL = null
    CG_FN_SIG = 'ptr %sender, ptr %payload'
    cgFunc(d)
    if CG_STUCK { return }
    CG_USES_THREADS = true
    CG_MAIN_MSG_SYM = '@__festina_on_message'
}

// ---------------------------------------------------------------------
// Functions.
//
// Emitted into CG_FUNCS before main is emitted at all, because the
// shared temp/label/uid counters must reach them first.

// One function's signature, registered. Split out of cgProgram's own
// hoisting pass because an ARROW function needs the identical
// registration at the point its expression is reached (claude.md #142)
// -- it has no name a forward reference could spell, so it is never
// part of the up-front pass, but everything a call site needs to know
// about it is the same.
void func cgRegisterFuncSignature(d:Node) {
    cgRegisterFuncSignatureAs(d, rawText(d, 'name'))
}

// claude.md #140: every function reachable anywhere in the program,
// registered before a single body is emitted -- which is what makes
// declaration ORDER stop mattering. The walk has to descend into
// exactly the shapes the analyzer's own mirror of it descends into: a
// function declared inside an `if` arm, a loop body or another
// function is still an ordinary global declaration, and one this pass
// missed would be reachable at analysis time and absent here, leaving
// the call with nothing to look up.
//
// A thread body is deliberately NOT walked: its functions are private
// to it, registered under mangled names by the thread declaration
// itself.
void func cgRegisterFuncSignaturesIn(stmts:arr[Node]) {
    int i = 0
    while i < stmts.length {
        Node s = stmts[i]
        if s.kind == 'FuncDecl' {
            cgRegisterFuncSignature(s)
            cgRegisterFuncSignaturesIn(cgBlockStmts(childOf(s, 'body')))
        } else if s.kind == 'EventHandler' {
            cgRegisterFuncSignaturesIn(cgBlockStmts(childOf(s, 'body')))
        } else if s.kind == 'Block' {
            cgRegisterFuncSignaturesIn(listOf(s, 'body'))
        } else if s.kind == 'IfStmt' {
            cgRegisterFuncSignaturesIn(cgBlockStmts(childOf(s, 'then')))
            Node orelse = childOf(s, 'orelse')
            if orelse != null {
                if orelse.kind == 'IfStmt' {
                    arr[Node] chain = []
                    chain.push(orelse)
                    cgRegisterFuncSignaturesIn(chain)
                } else {
                    cgRegisterFuncSignaturesIn(cgBlockStmts(orelse))
                }
            }
        } else if s.kind == 'WhileStmt' || s.kind == 'ForStmt' {
            cgRegisterFuncSignaturesIn(cgBlockStmts(childOf(s, 'body')))
        }
        i++
    }
}

// claude.md #210: the same registration under a chosen KEY, which a
// thread-private function needs -- two threads may each declare a
// `helper`, and a top-level one may exist besides, so the tables cannot
// be keyed by the source name.
void func cgRegisterFuncSignatureAs(d:Node, fname:text) {
    Ty rt = resolveTypeField(d, 'return_type')
    text rf = 'void'
    text rkey = ''
    if rt != null {
        if rt.kind == 'prim' { rf = rt.name }
        else { rf = '' }
        // A struct/container return is one `ptr` whatever it holds,
        // exactly like a parameter -- but the release a call result
        // eventually gets depends on WHICH, so the second half of the
        // key travels with it.
        if rf == '' || cgLtyOf(rf) == '' {
            text managedR = cgManagedFty(rt)
            if managedR != '' {
                rf = managedR
                if rt.kind == 'struct' { rkey = rt.name }
                else if rt.elem != null { rkey = rt.elem.name }
            }
        }
    }
    if rf == 'void' || cgLtyOf(rf) != '' || cgIsRefcounted(rf) {
        FN_RETKEY[fname] = rkey
    }
    if rf == 'void' || cgLtyOf(rf) != '' || cgIsRefcounted(rf) {
        FN_RET[fname] = rf
        // The parameter types too, joined -- a `null` ARGUMENT has no
        // type of its own and takes the parameter's, so a call site
        // needs the signature and not just the return. An entry is ''
        // for a parameter whose type this port does not spell, which
        // falls back to the untyped null exactly as the original does.
        arr[Node] ps = listOf(d, 'params')
        text joined = ''
        int pi = 0
        while pi < ps.length {
            if pi > 0 { joined = joined + '|' }
            joined = joined + cgDeclFty(ps[pi])
            pi++
        }
        FN_PARAMS[fname] = joined
        // claude.md #141: and the whole signature, encoded, so a bare
        // reference to this name can become a first-class VALUE with a
        // callable type. Separate from FN_PARAMS because that one
        // deliberately spells a non-scalar parameter as '' and a call
        // through a value cannot.
        FN_SIG[fname] = cgSigOfDeclNode(d)
    }
}

// The arrow functions emitted so far, so a repeated reference to the
// same one does not emit it twice.
map[int] CG_ARROWS = {}

// One field copied from one node to another, whichever shape it has.
// A type field is raw for a plain named type and a node for a compound
// one, and a synthesized declaration has to carry whichever the source
// node had rather than assuming either.
void func cgCopyField(dst:Node, src:Node, name:text) {
    Field f = fieldOf(src, name)
    if f.tag == 'raw' { addRaw(dst, name, f.raw) }
    else if f.tag == 'node' { addNode(dst, name, f.node) }
    else if f.tag == 'list' { addList(dst, name, f.list) }
}

// The synthesized declaration an arrow function compiles to, and the
// first-class value naming it. Built here rather than in the analyzer
// because the analyzer is a checker that annotates nothing else, and
// the NAME is the only part of it codegen cannot re-derive on its own.
//
// A void arrow's body is an ExprStmt -- the value is discarded -- and a
// non-void one's is a Return. That asymmetry is the language's own:
// `return <expr>` inside a void function is already a compile error, so
// the shape shown in the request would not typecheck as written.
Val func cgArrowFunc(e:Node) {
    Val none
    text name = rawText(e, 'arrow_name')
    if name == '' {
        cgUnported('an arrow function the analyzer did not name')
        return none
    }
    text sym = `@${name}`
    if CG_ARROWS[name] == null {
        CG_ARROWS[name] = 1
        Node blk = mk('Block')
        arr[Node] stmts = []
        Node bodyExpr = childOf(e, 'body')
        // A plain named type is stored as a RAW field rather than a
        // node (see addType), so the return type is copied field-and-
        // all rather than fetched as a child -- and the void test reads
        // the raw text, which is the only spelling it ever has.
        if rawText(e, 'return_type') == 'void' {
            Node es = mk('ExprStmt')
            addNode(es, 'expr', bodyExpr)
            stmts.push(es)
        } else {
            Node rs = mk('Return')
            addNode(rs, 'value', bodyExpr)
            addInt(rs, 'line', rawInt(e, 'line'))
            addInt(rs, 'column', rawInt(e, 'column'))
            stmts.push(rs)
        }
        addList(blk, 'body', stmts)
        Node d = mk('FuncDecl')
        addStr(d, 'name', name)
        cgCopyField(d, e, 'return_type')
        addList(d, 'params', listOf(e, 'params'))
        addNode(d, 'body', blk)
        addInt(d, 'line', rawInt(e, 'line'))
        addInt(d, 'column', rawInt(e, 'column'))
        cgRegisterFuncSignature(d)
        CG_FN_SYMBOL = sym
        cgFunc(d)
        if CG_STUCK { return none }
    }
    return cgFuncVal(sym, FN_SIG[name])
}

// claude.md #142: the save/restore wrapper. cgFuncBody has half a dozen
// early returns -- an unspellable parameter type, an escape analysis
// that gave up -- and every one of them used to leave the caller's
// buffer, scope and live list pointing at the abandoned function's.
// That is invisible for a TOP-LEVEL body, whose caller resets all of it
// anyway, and immediately fatal for a nested one: the enclosing body
// went on emitting into the inner function's buffer and resolving its
// own parameters against the inner function's empty scope, reporting
// them as unknown names. Found by a nested arrow inside another arrow's
// own body, which is the shape cases/arrow_numbering.f exists for.
//
// L_SNAME/L_ETY are deliberately not here: cgFuncBody does not reset
// them either, so saving them would change behaviour for every
// ordinary function rather than only for a nested one.
void func cgFunc(d:Node) {
    arr[text] wCur = CUR
    map[text] wLSlot = L_SLOT
    map[text] wLFty = L_FTY
    arr[text] wLive = CG_LIVE
    arr[int] wFrame = CG_FRAME
    arr[text] wParamLive = CG_PARAM_LIVE
    bool wInFunc = CG_IN_FUNC
    text wBlock = CG_BLOCK
    bool wTerm = CG_TERM
    text wFn = CG_FUNC_NAME
    text wRet = CG_FUNC_RET
    map[int] wEsc = CG_ESC
    cgFuncBody(d)
    CUR = wCur
    L_SLOT = wLSlot
    L_FTY = wLFty
    CG_LIVE = wLive
    CG_FRAME = wFrame
    CG_PARAM_LIVE = wParamLive
    CG_IN_FUNC = wInFunc
    CG_BLOCK = wBlock
    CG_TERM = wTerm
    CG_FUNC_NAME = wFn
    CG_FUNC_RET = wRet
    CG_ESC = wEsc
}

void func cgFuncBody(d:Node) {
    text name = rawText(d, 'name')
    text symbol = `@${name}`
    if CG_FN_SYMBOL != '' {
        symbol = CG_FN_SYMBOL
        CG_FN_SYMBOL = ''
    }
    // claude.md #210: the key this body's own signature was registered
    // under, which is not its source name for a thread-private
    // function. Consumed one-shot, like the symbol above.
    text key = name
    if CG_FN_KEY != '' {
        key = CG_FN_KEY
        CG_FN_KEY = ''
    }
    // claude.md #195: the thread-adapter handshake, consumed the same
    // one-shot way the symbol just above is -- an ordinary body clears
    // both and behaves exactly as it did before threads existed.
    text preKind = CG_FN_PRE
    CG_FN_PRE = ''
    text sigOverride = CG_FN_SIG
    CG_FN_SIG = ''
    text retF = FN_RET[key]
    if CG_FN_RET != '' {
        retF = CG_FN_RET
        CG_FN_RET = ''
    }
    text retL = 'void'
    if retF != 'void' { retL = cgLtyOf(retF) }
    if retF != 'void' && retL == '' { retL = 'ptr' }

    arr[Node] params = listOf(d, 'params')
    arr[text] sig = []
    arr[text] pnames = []
    arr[text] pftys = []
    arr[text] pltys = []
    arr[text] psnames = []
    arr[text] petys = []
    // claude.md #174: which parameters are amortized arrays, so a push
    // through one uses the wider header.
    arr[bool] pamors = []
    // claude.md #202: which parameters carry a trailing `?`. The
    // binding emitted for one is byte for byte an ordinary parameter's
    // MINUS the bookkeeping -- no owning copy, no retain, no tracking.
    arr[bool] pmanual = []
    int i = 0
    while i < params.length {
        text pn = rawText(params[i], 'name')
        text pf = cgDeclFty(params[i])
        text psname = ''
        text pety = ''
        text plty = cgLtyOf(pf)
        // claude.md #141/#142: a `func` PARAMETER carries its signature
        // in the element-type slot, exactly as a func LOCAL does (see
        // cgBindLocalDecl) -- without it a call through the parameter
        // has nothing to spell the argument and return types with, and
        // was refused. Only locals had ever been given it, because
        // until an arrow function existed nothing passed a function
        // as an argument.
        if pf == 'func' { pety = cgFuncSig(resolveTypeField(params[i], 'type_expr')) }
        if pf == '' {
            // A struct/arr[T]/map[T] parameter: one `ptr` in the
            // signature whatever it holds, so the caller's side needs
            // nothing special. What it needs is the same restrictions a
            // LOCAL of that type has, because the binding is released
            // by the same machinery.
            Ty pt = resolveTypeField(params[i], 'type_expr')
            pf = cgManagedFty(pt)
            if pf == '' {
                cgUnported('parameter of a non-scalar type')
                return
            }
            plty = 'ptr'
            if pf == 'blob' || pf == 'regex' || pf == 'ascii'
                    || pf == 'img' || pf == 'aud'
                    || pf == 'http' || pf == 'socket' || pf == 'url' {
                // A handle: one ptr, and nothing to say about elements
                // or fields. Its release is the runtime's own.
            } else if pf == 'struct' {
                psname = pt.name
            } else if pf == 'table' || pf == 'enum' {
                // A row or an enum parameter is a borrowed pointer,
                // like a struct one -- but its release is generated
                // from the TABLE or ENUM name, which is what `sname`
                // carries.
                psname = pt.name
            } else {
                pety = cgEtyOfTy(pt)
                if pety == '' {
                    cgUnported(`${pf} parameter of a non-scalar type`)
                    return
                }
                if cgStorableRefcounted(pf, pety) == false {
                    cgUnported(`${pf} parameter of ${pety}`)
                    return
                }
            }
        }
        bool pamor = false
        if pf == 'arr' {
            Ty apt = resolveTypeField(params[i], 'type_expr')
            if apt.amortized { pamor = true }
        }
        pamors.push(pamor)
        sig.push(`${plty} %arg.${pn}`)
        pnames.push(pn)
        pftys.push(pf)
        pltys.push(plty)
        psnames.push(psname)
        petys.push(pety)
        pmanual.push(fieldOf(params[i], 'manually_managed').raw == 'true')
        i++
    }
    text joined = ''
    int j = 0
    while j < sig.length {
        if j > 0 { joined = joined + ', ' }
        joined = joined + sig[j]
        j++
    }

    // A fresh local scope per function. Festina has no way to clear a
    // map in place, so the maps are replaced outright.
    map[text] freshSlot = {}
    map[text] freshFty = {}
    L_SLOT = freshSlot
    L_FTY = freshFty
    map[int] freshAmor = {}
    L_AMOR = freshAmor

    // claude.md #74: the whole body's escaping-name set, computed
    // BEFORE any parameter is bound, because binding is the first thing
    // that needs it -- a text parameter the body lets escape takes an
    // owning copy, one it only reads does not.
    map[int] escSet = findEscapingNames(cgBlockStmts(childOf(d, 'body')))
    if ESC_UNKNOWN {
        cgUnported(`escape analysis: expression ${ESC_UNKNOWN_KIND}`)
        return
    }
    // The wrapper puts CG_ESC back; this only installs this body's own.
    CG_ESC = escSet

    // Into a buffer of this function's OWN, appended to CG_FUNCS only
    // once the body is finished. That is not tidiness: a per-type
    // release cascade is generated LAZILY, at the first release site
    // that needs it, which is somewhere inside a body -- and it must
    // land in the module BEFORE the function whose body asked for it,
    // because the original builds each body in a local list and
    // extends the shared one only at the end. Streaming straight into
    // CG_FUNCS would drop the generated function into the middle of
    // the definition that triggered it.
    arr[text] body = []
    CUR = body
    CG_IN_FUNC = true
    CG_FUNC_NAME = key
    CG_FUNC_RET = retF
    if sigOverride != '' { joined = sigOverride }
    cgOut(`define ${retL} ${symbol}(${joined}) {`)
    cgBlockLabel(cgLabel('entry'))
    // claude.md #195: an adapter's own prologue -- a thread's state
    // initializers, or the `%sender`/`%payload` unboxing that makes the
    // two queue values look like ordinary parameter registers. It runs
    // BEFORE a single parameter is bound, because the registers the
    // binding loop reads are exactly what it produces.
    if preKind != '' { cgAdapterPrologue(preKind, pnames) }

    // A fresh live-value list per function: a frame left over from a
    // previous function would be freed inside this one. Both are reset
    // before the parameter stores below, because an escaping text
    // parameter is tracked there.
    arr[text] freshLive = []
    arr[int] freshFrames = []
    arr[text] freshParams = []
    CG_LIVE = freshLive
    CG_FRAME = freshFrames
    CG_PARAM_LIVE = freshParams

    // One pass, alloca and binding together per parameter, because the
    // UID ORDER is observable: an escaping parameter's binding may
    // GENERATE a function of its own (the unwind wrapper claude.md
    // #236 registers it with), and that generation happens between
    // this parameter's slot and the next one's. Two separate loops
    // took every slot's uid first and left the generated function
    // numbered after all of them. The allocas still come out grouped
    // at the top -- hoisting does that, not this loop.
    int q = 0
    while q < pnames.length {
        text slot = `%${pnames[q]}.${cgUid()}`
        cgOut(`  ${slot} = alloca ${pltys[q]}`)
        if pftys[q] == 'text' && pmanual[q] == false {
            cgOut(`  ${slot}.ap = alloca ptr`)
            cgOut(`  ${slot}.aplen = alloca i64`)
        }
        if pmanual[q] { CG_MANUAL[slot] = 1 }
        L_SLOT[pnames[q]] = slot
        L_FTY[pnames[q]] = pftys[q]
        if pamors[q] { L_AMOR[pnames[q]] = 1 }
        if psnames[q] != '' { L_SNAME[pnames[q]] = psnames[q] }
        if petys[q] != '' { L_ETY[pnames[q]] = petys[q] }
        text arg = `%arg.${pnames[q]}`
        if pftys[q] == 'text' && pmanual[q] == false {
            cgOut(`  store ptr null, ptr ${slot}.ap`)
            cgOut(`  store i64 0, ptr ${slot}.aplen`)
            if escSet[pnames[q]] != null {
                // claude.md #83/#84: a parameter the body reassigns --
                // or lets escape any other way -- must own its own
                // buffer, because the CALLER still owns what it passed
                // and will free it. One the body only reads borrows it
                // for the call's duration and copies nothing.
                text owned = cgTmp()
                cgOut(`  ${owned} = call ptr @festina_text_own(ptr ${arg})`)
                arg = owned
                CG_PARAM_LIVE.push(`text|${slot}|`)
                // Before the binding store, not after: a parameter's
                // store IS the last thing its binding does, and the
                // original registers it here. claude.md #236.
                cgCleanupPush('text', slot, '')
            }
        } else if cgIsRefcounted(pftys[q]) && pmanual[q] == false {
            if escSet[pnames[q]] != null {
                // The refcounted counterpart of the text copy above.
                // A text parameter the body lets escape takes its OWN
                // buffer, because text is copy-on-alias; a refcounted
                // one takes its own reference instead. Either way the
                // caller still owns what it passed, so the binding must
                // not end up sharing the caller's single claim on it.
                cgOut(`  call void @festina_retain(ptr ${arg})`)
                CG_PARAM_LIVE.push(`${pftys[q]}|${slot}|${petys[q]}${psnames[q]}`)
                cgCleanupPush(pftys[q], slot, `${petys[q]}${psnames[q]}`)
            }
        }
        cgOut(`  store ${pltys[q]} ${arg}, ptr ${slot}`)
        q++
    }
    // Through cgBlockInto, not a loop of its own: the helper resets
    // CG_TERM on entry, and without that a function whose body does not
    // return inherits the flag from whichever function was emitted
    // before it and silently loses its `ret void`.
    cgBlockInto(childOf(d, 'body'))
    if retF == 'void' {
        if CG_TERM == false {
            cgFreeParams()
            cgOut('  ret void')
        }
    }
    cgOut('}')
    cgOut('')
    int b = 0
    while b < body.length {
        CG_FUNCS.push(body[b])
        b++
    }

    // claude.md #74 stage 2: registered AFTER the body, so a LATER
    // function's own analysis can exempt a call argument this one
    // proves safe -- and an earlier one cannot. The order functions are
    // emitted in is part of the answer.
    escRegisterParams(name, params, escSet)
}

// ---------------------------------------------------------------------
// The module.

// claude.md #236: does this subtree contain a `try` anywhere -- inside
// any function, handler, thread body or nested block? A generic walk
// over every node's own fields, rather than a per-statement case list,
// so a shape this port has not thought about cannot be missed.
//
// Only `try` counts, not `throw`: with no try anywhere a throw is
// fail(), there is nothing to unwind to, and the cleanup stack would
// be pure cost.
bool func cgContainsTry(n:Node) {
    if n == null { return false }
    if n.kind == 'TryStmt' { return true }
    int i = 0
    while i < n.fields.length {
        Field f = n.fields[i]
        if f.tag == 'node' {
            if cgContainsTry(f.node) { return true }
        } else if f.tag == 'list' {
            int j = 0
            while j < f.list.length {
                if cgContainsTry(f.list[j]) { return true }
                j++
            }
        }
        i++
    }
    return false
}

void func cgProgram(body:arr[Node], srcPath:text) {
    // Decided once, up front, for the whole program: every function
    // body emitted below needs to know it, and the first one emitted
    // may well come before the try itself.
    int tq = 0
    while tq < body.length {
        if cgContainsTry(body[tq]) { CG_HAS_TRY = true }
        tq++
    }
    // claude.md #341: which names are `test` groups, collected for the
    // whole program before anything is emitted. Not as each declaration
    // is REACHED, because functions are emitted before the top-level
    // statements run and an assertion inside a function body would be
    // generated while the set was still empty -- which is exactly the
    // bug `bootstrap/cases/test_groups.f` found in the original
    // implementation on its first run.
    int tn = 0
    while tn < body.length {
        if body[tn].kind == 'TestDecl' {
            text tgn = rawText(body[tn], 'name')
            TEST_NAMES[tgn] = true
            // The slot exists for the whole module, and starts at -1
            // rather than 0 because 0 is a real group id: a slot read
            // before its declaration ran would otherwise file
            // assertions under whichever group happened to be first.
            // festina_test_assert ignores a negative group, so the
            // accident is a no-op instead of a wrong report.
            if CG_TESTS { CG_EXTRA.push(`@__festina_test_${tgn} = global i64 -1`) }
        }
        tn++
    }
    cgEmit('; ModuleID = "festina"')
    cgEmit(`; generated from ${srcPath} -- claude.md #47`)
    // claude.md #332: whether any weak field is declared has to be
    // known BEFORE the prelude goes out, and the per-field tables are
    // not built until the struct walk below -- so this one fact is
    // scanned for ahead of time. The four declarations are conditional
    // because emitting them always costs nothing at runtime and still
    // changes the IR of every module, which in a byte-exact
    // differential test is the whole of the difference between paying
    // nothing for a feature and paying something.
    int ws = 0
    while ws < body.length {
        if body[ws].kind == 'StructDecl' {
            arr[Node] wfs = listOf(body[ws], 'fields')
            int wf = 0
            while wf < wfs.length {
                if rawBool(wfs[wf], 'weak') { CG_USES_WEAK = true }
                wf++
            }
        }
        ws++
    }
    int i = 0
    while i < CG_PRE.length {
        cgEmit(CG_PRE[i])
        // Straight after the last intrinsic, which is where the
        // original's own list puts them.
        if CG_PRE[i] == 'declare double @llvm.trunc.f64(double)' {
            if CG_USES_WEAK {
                cgEmit('declare ptr @festina_weak_ref(ptr)')
                cgEmit('declare ptr @festina_weak_get(ptr)')
                cgEmit('declare void @festina_weak_drop(ptr)')
                cgEmit('declare void @festina_weak_died(ptr)')
            }
        }
        // claude.md #341: declared only in a test build, because
        // festina_runtime_test.c is linked only then -- a declare for a
        // symbol no object provides would be a lie in the IR about what
        // the program depends on, and 11.7.3's promise is exactly about
        // what an ordinary build contains. The position is the
        // original's: straight after festina_release_check.
        if CG_PRE[i] == 'declare i8 @festina_release_check(ptr)' {
            if CG_TESTS {
                cgEmit('declare i64 @festina_test_group(ptr)')
                cgEmit('declare void @festina_test_assert(i64, i8, ptr, ptr)')
                cgEmit('declare void @festina_test_report()')
                cgEmit('declare i64 @festina_test_failures()')
            }
        }
        i++
    }

    // claude.md #176: every enum, BEFORE any struct's storage is
    // emitted. Which structs carry the widened header is a property of
    // the enums that name them, and a struct may be declared above the
    // enum that makes it a member -- so this cannot wait for the walk
    // below to reach the declaration.
    int ed = 0
    while ed < body.length {
        if body[ed].kind == 'EnumDecl' { cgEnumDecl(body[ed]) }
        ed++
    }

    // One type definition per declared struct, in source order,
    // directly after the runtime's own -- the struct-definition section
    // festina/codegen.py builds from `analyzed.structs`, whose key
    // order is registration order.
    int sd = 0
    while sd < body.length {
        Node d = body[sd]
        if d.kind == 'StructDecl' {
            text sn = rawText(d, 'name')
            arr[Node] fs = listOf(d, 'fields')
            text row = ''
            int fi = 0
            while fi < fs.length {
                Ty ft = resolveTypeField(fs[fi], 'type_expr')
                text flty = cgFieldType(ft)
                if fi > 0 { row = row + ', ' }
                row = row + flty
                text fname = rawText(fs[fi], 'name')
                text key = `${sn}.${fname}`
                SF_IDX[key] = fi
                SF_LTY[key] = flty
                text ffty = cgDeclFty(fs[fi])
                if ffty == '' { ffty = cgManagedFty(ft) }
                SF_FTY[key] = ffty
                if ffty == 'struct' || ffty == 'enum' { SF_SNAME[key] = ft.name }
                if ffty == 'arr' || ffty == 'map' {
                    if ft.elem != null {
                        SF_ETY[key] = cgEtyOfTy(ft)
                    }
                }
                // claude.md #141: a `func` field carries its SIGNATURE
                // in the element-type slot, exactly as a func local and
                // a func parameter do -- without it a call through the
                // field has nothing to spell its argument and return
                // types with.
                if ffty == 'func' { SF_ETY[key] = cgFuncSig(ft) }
                // claude.md #332: recorded here with the rest of the
                // per-field facts, and the TARGET recorded alongside --
                // the free-time notification is emitted per released
                // type, which only the target's own name can select.
                if rawBool(fs[fi], 'weak') {
                    SF_WEAK[key] = 1
                    CG_USES_WEAK = true
                    if ffty == 'struct' { SF_WEAK_TARGET[ft.name] = 1 }
                }
                if ft != null {
                    if ft.amortized { SF_AMOR[key] = 1 }
                }
                fi++
            }
            bool plain = true
            int pf = 0
            while pf < fs.length {
                text pk = `${sn}.${rawText(fs[pf], 'name')}`
                text pfty = SF_FTY[pk]
                if pfty != 'int' && pfty != 'float' && pfty != 'bool' { plain = false }
                pf++
            }
            if plain { SF_PLAIN[sn] = 1 }
            // The field names in declaration order, joined -- a
            // release cascade walks them and the per-field tables are
            // keyed by name, so the order has to be recoverable from
            // the struct alone.
            text fnames = ''
            int fn2 = 0
            while fn2 < fs.length {
                if fn2 > 0 { fnames = fnames + '|' }
                fnames = fnames + rawText(fs[fn2], 'name')
                fn2++
            }
            SF_NAMES[sn] = fnames
            cgEmit(`%struct.${sn} = type { ${row} }`)
        }
        sd++
    }

    // claude.md #70: the DatabaseURL directive, lifted out before any
    // statement is emitted. festina/imports.py strips it from the
    // ENTRY file's body and enforces that it is that file's first
    // statement; by the time it reaches here the bodies are already
    // merged, so position has been settled and all that is left is to
    // find it and take it out of the run.
    int du = 0
    while du < body.length {
        Node ds = body[du]
        if ds.kind == 'ExprStmt' {
            Node dex = childOf(ds, 'expr')
            if dex != null {
                if dex.kind == 'Assign' {
                    Node dtg = childOf(dex, 'target')
                    if dtg != null {
                        if dtg.kind == 'Identifier' {
                            if rawText(dtg, 'name') == 'DatabaseURL' {
                                CG_DB_URL = childOf(dex, 'value')
                            }
                        }
                    }
                }
            }
        }
        du++
    }

    // Every declared `table`'s columns, before anything is emitted.
    // A table's own declaration produces no code at all -- what it
    // produces is a line in main's prologue, which is built long after
    // this point, so all that happens here is recording.
    int td = 0
    while td < body.length {
        if body[td].kind == 'TableDecl' {
            Node t = body[td]
            text tn = rawText(t, 'name')
            arr[Node] tcols = listOf(t, 'fields')
            text cnames = ''
            text ctypes = ''
            int ci = 0
            while ci < tcols.length {
                if ci > 0 {
                    cnames = cnames + '|'
                    ctypes = ctypes + '|'
                }
                text colName = rawText(tcols[ci], 'name')
                cnames = cnames + colName
                // The SQL type is the column's type expression SPELLED
                // OUT, not a resolved type: festina_sync_table matches
                // on the source's own word, and `analyzed.tables` keeps
                // the raw type-expr string for exactly that reason. A
                // column whose type is not a bare name has no such
                // word (and no SQL type either), so it stops the port
                // rather than being guessed at.
                if fieldOf(tcols[ci], 'type_expr').tag != 'raw' {
                    cgUnported('table column of a non-scalar type')
                    return
                }
                text colType = rawText(tcols[ci], 'type_expr')
                ctypes = ctypes + colType
                // A row's slots are flat 8-byte cells in DECLARATION
                // order, so a column's index is its offset divided by
                // eight -- unlike a struct field, whose offset only
                // LLVM knows.
                TB_IDX[`${tn}.${colName}`] = ci
                TB_FTY[`${tn}.${colName}`] = colType
                ci++
            }
            TBL_ORDER.push(tn)
            TBL_COLS[tn] = cnames
            TBL_TYPES[tn] = ctypes
            TBL_NCOLS[tn] = tcols.length
        }
        td++
    }

    // argv is registered with no VarDecl of its own (claude.md #150),
    // so its storage is emitted unconditionally, for every module.
    cgEmit('')
    cgEmit('@argv.header = global {i64, %struct._FestinaArray} {i64 -1, %struct._FestinaArray zeroinitializer}')
    cgEmit('@argv = global ptr getelementptr({i64, %struct._FestinaArray}, ptr @argv.header, i32 0, i32 1)')
    // And registered like any other global, because that is exactly
    // what it is from here on. claude.md #150: the only thing special
    // about argv is its INITIAL value, which main() stores from the
    // real argc/argv rather than from a user-written initializer --
    // every read, copy, index and free of it is an ordinary
    // `arr[text]` global's.
    G_SLOT['argv'] = '@argv'
    G_FTY['argv'] = 'arr'
    G_ETY['argv'] = 'text'

    // Every top-level declaration's storage, in source order.
    int g = 0
    while g < body.length {
        Node d = body[g]
        // claude.md #195: a thread's own private state is ordinary
        // globals under a namespaced name, registered HERE rather than
        // with the thread's bodies, so they interleave with top-level
        // declarations in exactly the source order the original's one
        // global scope gives them.
        if d.kind == 'ThreadDecl' { cgThreadPoolStateGlobals(d) }
        if d.kind == 'VarDecl' {
            text gn = rawText(d, 'name')
            text gf = cgDeclFty(d)
            if gf != '' {
                text gl = cgLtyOf(gf)
                // claude.md #91: a colour's zero is its 'none'
                // sentinel, not 0 -- and cgZeroFor cannot tell the two
                // apart, because a colour and an int are the same i64
                // by then. The FTY is what still knows.
                text gz = cgZeroFor(gl)
                if gf == 'color' { gz = cgNullValue('color') }
                cgEmit(`@${gn} = global ${gl} ${gz}`)
                // claude.md #243: a text binding carries an append
                // shadow -- the buffer it is growing in place and how
                // much of it is used -- alongside the pointer itself.
                if gf == 'text' {
                    cgEmit(`@${gn}.ap = global ptr null`)
                    cgEmit(`@${gn}.aplen = global i64 0`)
                }
                G_SLOT[gn] = `@${gn}`
                G_FTY[gn] = gf
                if gf == 'func' { G_ETY[gn] = cgFuncSig(resolveTypeField(d, 'type_expr')) }
            } else {
                // A managed global's storage is its payload wrapped in
                // a {refcount, payload} header, with the visible
                // pointer GEP'd past the count -- exactly argv's own
                // shape above. The count is -1, the immortal sentinel:
                // a global is reachable until the process exits, so
                // nothing ever releases it.
                Ty gt = resolveTypeField(d, 'type_expr')
                // A blob is a HANDLE, not a value with storage of its
                // own: there is no payload to wrap in a header, only a
                // pointer that starts null. So it takes the plain form
                // a scalar global takes, not the {refcount, payload}
                // one every other refcounted global has.
                text handleG = cgManagedFty(gt)
                // claude.md #174/#176/#197: an amortized array joins
                // the handle list too -- it has no bare declaration to
                // start empty from, because the language requires one
                // to have an initializer, so the null is overwritten
                // before any program could observe it.
                bool plainNullG = false
                if handleG == 'blob' || handleG == 'regex' || handleG == 'ascii'
                        || handleG == 'img' || handleG == 'aud'
                        || handleG == 'enum' || handleG == 'table'
                        || handleG == 'http' || handleG == 'socket' || handleG == 'url' {
                    plainNullG = true
                }
                if gt != null {
                    if gt.amortized { plainNullG = true }
                }
                if plainNullG {
                    cgEmit(`@${gn} = global ptr null`)
                    G_SLOT[gn] = `@${gn}`
                    G_FTY[gn] = handleG
                    if gt.kind == 'enum' || gt.kind == 'table' { G_SNAME[gn] = gt.name }
                    if gt.amortized {
                        G_AMOR[gn] = 1
                        if gt.elem != null { G_ETY[gn] = cgEtyOfTy(gt) }
                    }
                }
                text payload = cgPayloadFor(gt)
                if payload != '' && plainNullG == false {
                    // claude.md #176: a struct that is a member of a
                    // pure-struct enum carries the widened header here
                    // too, in static form -- tag first, refcount
                    // second, so the count stays at exactly payload-8
                    // whichever shape a struct has. The count is still
                    // the immortal sentinel; the tag is a real constant,
                    // because a global already knows its own concrete
                    // type.
                    text gtag = ''
                    if gt.kind == 'struct' { gtag = cgStructTag(gt.name) }
                    if gtag != '' {
                        cgEmit(`@${gn}.header = global {ptr, i64, ${payload}} {ptr ${gtag}, i64 -1, ${payload} zeroinitializer}`)
                        cgEmit(`@${gn} = global ptr getelementptr({ptr, i64, ${payload}}, ptr @${gn}.header, i32 0, i32 2)`)
                    } else {
                        cgEmit(`@${gn}.header = global {i64, ${payload}} {i64 -1, ${payload} zeroinitializer}`)
                        cgEmit(`@${gn} = global ptr getelementptr({i64, ${payload}}, ptr @${gn}.header, i32 0, i32 1)`)
                    }
                    G_SLOT[gn] = `@${gn}`
                    G_FTY[gn] = cgManagedFty(gt)
                    if gt.kind == 'struct' { G_SNAME[gn] = gt.name }
                    if gt.kind == 'arr' || gt.kind == 'map' {
                        if gt.elem != null {
                            G_ETY[gn] = cgEtyOfTy(gt)
                        }
                    }
                }
            }
        }
        g++
    }

    // Function signatures are registered before any body is emitted,
    // so a call can precede its declaration -- function hoisting
    // (claude.md #58) is a language rule, not an ordering accident.
    cgRegisterFuncSignaturesIn(body)

    // claude.md #208: the program-wide outbound message type, resolved
    // before any body is emitted -- a thread declared ABOVE the
    // top-level `on message` still sends to it, so discovering this in
    // source order would be too late for exactly one file in ten.
    int mm0 = 0
    while mm0 < body.length {
        if body[mm0].kind == 'EventHandler' {
            if rawText(body[mm0], 'name') == 'message' {
                arr[Node] mps = listOf(body[mm0], 'params')
                if mps.length == 2 {
                    CG_MAIN_MSG_IN = cgThreadDesc(resolveTypeField(mps[1], 'type_expr'),
                                                  fieldOf(mps[1], 'manually_managed').raw == 'true')
                }
            }
        }
        mm0++
    }

    // claude.md #217: and every target's REPLY type, from the callback
    // side. Also before any body, and for the same reason: a
    // `t.reply(x)` can appear above the `.callback(fn)` that names its
    // type, and often does.
    int rt = 0
    while rt < body.length {
        cgDiscoverReplyTypes(body[rt])
        rt++
    }

    // Bodies next, into their own buffer, so the shared counters reach
    // them before main.
    int fb = 0
    while fb < body.length {
        if body[fb].kind == 'FuncDecl' {
            CG_STUCK = false
            cgFunc(body[fb])
        }
        // claude.md #40: `on NAME(...)` compiles to a real void
        // function, exactly like any other body -- it is a LISTENER,
        // not something Festina code calls by name, so it is never
        // registered as an ordinary callable. A name the runtime has
        // no event for still compiles, so a typo in one is dead code
        // rather than an error; it simply never fires.
        if body[fb].kind == 'ThreadDecl' {
            CG_STUCK = false
            cgThreadDecl(body[fb])
        }
        if body[fb].kind == 'EventHandler' {
            CG_STUCK = false
            text evName = rawText(body[fb], 'name')
            // claude.md #208: the one top-level `on message` is not an
            // ordinary event handler at all -- its two parameters
            // arrive as a boxed thread-queue payload, the same shape a
            // thread's own adapter unboxes, rather than as two already
            // typed LLVM parameters -- so it has its own emitter.
            if evName == 'message' {
                cgMainOnMessage(body[fb])
                fb++
                continue
            }
            text evSym = `@__festina_on_${evName}`
            CG_FN_SYMBOL = evSym
            CG_FN_RET = 'void'
            cgFunc(body[fb])
            if CG_STUCK == false {
                if CG_EVENT_REG[evName] != null {
                    CG_USES_WINDOW = true
                    CG_EVENTS.push(`${evName}|${evSym}`)
                }
                // claude.md #151: the four connection handlers are not
                // window events. Declaring one without ever opening a
                // port is legal -- it simply never fires -- but it
                // still links the HTTP runtime, because these symbols
                // reference it.
                if HTTP_EVENT_REG[evName] != null {
                    CG_USES_HTTP = true
                    CG_HTTP_HANDLERS[evName] = evSym
                }
            }
        }
        fb++
    }

    // Then main's own statements.
    CUR = CG_MAIN
    // main gets a fresh local scope too, and for the same reason every
    // function does. Without this it inherits whichever function was
    // emitted LAST -- so a top-level `int i = 0` that shadows nothing
    // at all would resolve to some unrelated body's `%i.685`, storing
    // into a slot that is not in scope and leaving the global it just
    // declared untouched. Invisible until a driver's top level shared
    // a name with a function local, which is to say until now.
    map[text] mainSlot = {}
    map[text] mainFty = {}
    L_SLOT = mainSlot
    L_FTY = mainFty
    // claude.md #74 over main's own body, for the same reason every
    // function gets it. What this reaches is a local declared inside a
    // NESTED block at the top level -- `text row = a + b` in a
    // top-level `while` -- which is an ordinary alloca and, without an
    // escaping-name set, gets the wrong storage answer. Top-level
    // declarations themselves are globals and are unaffected; the
    // analysis input is the same whole-body statement list a function
    // gets.
    CG_ESC = findEscapingNames(body)
    if ESC_UNKNOWN {
        cgUnported(`escape analysis: expression ${ESC_UNKNOWN_KIND}`)
    }
    cgOut('define void @__festina_main() {')
    cgBlockLabel('entry')
    CG_TERM = false
    arr[text] mainLive = []
    arr[int] mainFrames = []
    CG_LIVE = mainLive
    CG_FRAME = mainFrames
    cgPushFrame()
    CG_AT_TOPLEVEL = true
    int s = 0
    while s < body.length {
        CG_STUCK = false
        cgStmt(body[s])
        s++
    }
    CG_AT_TOPLEVEL = false
    cgPopFrame()
    cgOut('  ret void')
    cgOut('}')
    cgOut('')
    cgOut('define i32 @main(i32 %argc, ptr %argv_raw) {')
    cgBlockLabel('entry')
    cgOut('  call void @festina_runtime_init()')
    cgOut('  %argv_arr = call ptr @festina_argv_array(i32 %argc, ptr %argv_raw)')
    cgOut('  store ptr %argv_arr, ptr @argv')
    // A program with scheduled callbacks needs a blocking loop for
    // them to fire in -- the pure-POSIX one, which lives in the core
    // translation unit, so a timers-only program never links the
    // graphics object just to wait. The shutdown handler goes with it:
    // the loop polls festina_shutdown_requested() once per iteration,
    // which is what makes installing one meaningful here.
    // Every loop below polls festina_shutdown_requested() once per
    // iteration, which is what makes installing a handler meaningful:
    // the gate is "a poll point is guaranteed to run soon", not
    // "timers specifically".
    // claude.md #195: a thread-only program ends up in the timer
    // loop below, which polls festina_shutdown_requested() the same
    // once-per-iteration way every other loop here does, so it meets
    // the same "a poll point is guaranteed to run soon" test.
    if CG_USES_TIMERS || CG_USES_WINDOW || CG_USES_HTTP || CG_USES_THREADS {
        cgOut('  call void @festina_install_shutdown_handler()')
    }
    // claude.md #151: the four connection handlers, registered
    // unconditionally -- an http or websocket connection has nothing to
    // do with a window, so these are not part of the graphics-gated
    // loop further down.
    int he = 0
    while he < HTTP_EVENT_ORDER.length {
        text hn = HTTP_EVENT_ORDER[he]
        if CG_HTTP_HANDLERS[hn] != null {
            cgOut(`  call void @${HTTP_EVENT_REG[hn]}(ptr ${CG_HTTP_HANDLERS[hn]})`)
        }
        he++
    }
    // claude.md #160: openSecurePort or an outbound send. Deliberately
    // NOT folded into the database block below -- a port-only program
    // has no tables and would skip the whole thing, and then never
    // listen at all.
    if CG_USES_HTTPS {
        cgOut('  call void @festina_register_tls_hooks()')
    }
    // claude.md #101/#199: the image decoder is registered here, before
    // anything could decode an img column -- and before any thread is
    // spawned, so no thread's own on_load can race this store. Only for
    // a program that already links the feature, so the symbol exists.
    // The audio decoder goes FIRST, which is the original's order
    // rather than an alphabetical accident.
    // claude.md #222: a bare send's own reply is marshaled onto main
    // through the async-io worker pool, so the hooks have to be
    // registered even for a program that touches no other async io --
    // without them the dispatch falls back to an inline, same-thread
    // call, which is the whole thing that form exists to avoid.
    if CG_USES_ASYNC_IO {
        cgOut('  call void @festina_register_async_io_hooks()')
    }
    // claude.md #166: registered whether or not this program also opens
    // a window -- harmless either way, and it is what lets the window's
    // own event loop service an open port when main ends there instead.
    if CG_USES_HTTP {
        cgOut('  call void @festina_register_http_service_hooks()')
    }
    if CG_USES_AUDIO {
        cgOut('  call void @festina_set_audio_decoder(ptr @festina_audio_from_bytes)')
    }
    if CG_USES_GRAPHICS_CODE {
        cgOut('  call void @festina_set_image_decoder(ptr @festina_image_from_bytes)')
    }
    // claude.md #195: every declared thread is registered and spawned
    // here, in main's own prologue, BEFORE __festina_main runs a single
    // top-level statement -- so a thread is already alive and idling by
    // the time the program's first line could name it. It comes after
    // the two decoder hooks for the reason those moved up here: a
    // thread's own on_load can start running the instant it is spawned,
    // and racing it to store the same function pointer is a real data
    // race even when the value never differs.
    if CG_USES_THREADS {
        cgOut('  call void @festina_register_thread_hooks()')
        // claude.md #208: registered once, whenever ANY thread exists.
        // A program with a thread but no top-level `on message` skips
        // it entirely rather than passing a null the drain step would
        // then have to check on every iteration.
        if CG_MAIN_MSG_SYM != '' {
            cgOut(`  call void @festina_set_global_message_handler(ptr ${CG_MAIN_MSG_SYM})`)
        }
        // The outbound release is the SAME program-wide message type
        // for every thread -- there is one receiver in that direction
        // -- so it is computed once, outside the loop.
        text mainOutRel = '@free'
        if CG_MAIN_MSG_IN != '' { mainOutRel = cgThreadReleaseFn(CG_MAIN_MSG_IN) }
        int th = 0
        while th < CG_THREADS.length {
            text tn = CG_THREADS[th]
            // A thread with no inbound type still gets a real
            // (never-called) pointer here: `@free` is harmless and
            // saves the C side a NULL check.
            text inRel = '@free'
            if CG_TH_IN[tn] != '' { inRel = cgThreadReleaseFn(CG_TH_IN[tn]) }
            cgOut(`  %__thread_${tn} = call ptr @festina_thread_register(ptr @__festina_thread_${tn}_on_load, ptr @__festina_thread_${tn}_on_message, ptr @__festina_thread_${tn}_on_exit, ptr ${inRel}, ptr ${mainOutRel})`)
            cgOut(`  store ptr %__thread_${tn}, ptr @__festina_thread_${tn}_handle`)
            // claude.md #207: registered BEFORE the spawn, like the two
            // release hooks above it, so there is no window after the
            // OS thread starts in which db_close is still null. A
            // thread that declared no DatabaseURL leaves it null, which
            // is the same no-op every undeclared handler already is.
            if CG_TH_DB[tn] != null {
                text closeSym = cgThreadDbCloseTrampoline(tn)
                cgOut(`  call void @festina_thread_set_db_close(ptr %__thread_${tn}, ptr ${closeSym})`)
            }
            // claude.md #212/#248: a thread's own HTTP context. A
            // thread that declared one of the four connection handlers
            // gets the real service pass and the give-request hook, so
            // its worker joins the bounded-poll dispatch loop; one that
            // only ever SENDS gets nulls for both and keeps its
            // efficient indefinite wait, but still gets the teardown --
            // nothing else in this runtime frees its pooled outbound
            // connections when it is killed.
            if CG_TH_HTTP[tn] != null || CG_USES_HTTP {
                text svc = 'null'
                text give = 'null'
                if CG_TH_HTTP[tn] != null {
                    svc = '@festina_thread_http_service_pass'
                    give = '@festina_thread_deliver_given_request'
                }
                cgOut(`  call void @festina_thread_set_http_context(ptr %__thread_${tn}, ptr ${svc}, ptr @festina_thread_http_teardown, ptr ${give})`)
            }
            cgOut(`  call void @festina_thread_spawn(ptr %__thread_${tn})`)
            th++
        }
    }
    // claude.md #29-31: the database is opened and every declared table
    // synced HERE, in main's own prologue, before __festina_main runs a
    // single statement -- so a top-level query in the program's very
    // first line already has a schema to query. Every table is synced
    // whether or not anything queries it, which is both simpler than
    // tracking use and free: festina_sync_table does nothing to a table
    // already shaped right.
    cgSyncTables()
    // claude.md #178: deliberately NOT festina_graphics_init here.
    // Registration only ever stores a function pointer, so it has no
    // ordering dependency -- opening the window before __festina_main
    // would force a program through a visible open-then-resize instead
    // of opening at the size its own top-level setClientWidth chose.
    int ev = 0
    while ev < CG_EVENTS.length {
        arr[text] evp = CG_EVENTS[ev].split('|')
        cgOut(`  call void @${CG_EVENT_REG[evp[0]]}(ptr ${evp[1]})`)
        ev++
    }
    cgOut('  call void @__festina_main()')
    // claude.md #40: a canvas only means something while a window is
    // actually open, so this blocks here -- after the entry function
    // has run and had its chance to draw.
    // claude.md #195: `|| CG_USES_THREADS` -- a program that only ever
    // declares a thread still needs this loop running, both to keep the
    // process alive while that thread idles and to drain its outbound
    // messages, which the timer loop checks once per iteration whatever
    // it was entered for.
    if CG_USES_WINDOW { cgOut('  call void @festina_run_event_loop()') }
    // claude.md #151/#166: the single-threaded poll loop that services
    // connections AND fires pending timers, so it fully subsumes the
    // timer loop below whenever both are in play. Only reached with no
    // window: a program with both takes the branch above, where the
    // event loop services the port itself.
    else if CG_USES_HTTP { cgOut('  call void @festina_run_http_loop()') }
    else if CG_USES_TIMERS || CG_USES_ASYNC_IO || CG_USES_THREADS { cgOut('  call void @festina_run_timer_loop()') }
    // The last thing main does, and only when there is a database to
    // close: for a program that never opens one this call would be the
    // single live reference into the runtime's SQLite code, which on
    // wasm is the difference between linking the whole vendored engine
    // and dropping it.
    if TBL_ORDER.length > 0 || CG_USES_SQLITE {
        cgOut('  %final_db = load ptr, ptr @__festina_db')
        cgOut('  call void @festina_db_close(ptr %final_db)')
    }
    // claude.md #340: answer whatever possible roots are still waiting
    // in the deferred-root buffer. specification.md 13.3 promises a
    // cycle is collected before the program exits, and without this the
    // last partial batch would not be. Unconditional: the call
    // early-returns on an empty buffer, and a gate would have to read
    // state that is only complete once every release wrapper has been
    // generated.
    cgOut('  call void @festina_cycle_flush()')
    // claude.md #341: specification.md 11.7.4 -- the report prints
    // after the program's own execution ends, and the exit code is
    // non-zero exactly when something failed, which is what makes
    // `festina test` usable in a pipeline. Only in a test build; an
    // ordinary one returns 0 as it always did.
    if CG_TESTS {
        cgOut('  call void @festina_test_report()')
        text fails = cgTmp()
        text failed = cgTmp()
        text code = cgTmp()
        cgOut(`  ${fails} = call i64 @festina_test_failures()`)
        cgOut(`  ${failed} = icmp ne i64 ${fails}, 0`)
        cgOut(`  ${code} = select i1 ${failed}, i32 1, i32 0`)
        cgOut(`  ret i32 ${code}`)
    } else {
        cgOut('  ret i32 0')
    }
    cgOut('}')

    // The section layout festina/codegen.py's own `generate` builds:
    // an empty extra-globals section and its separator, then the
    // function definitions (each already followed by its own blank
    // line), then a separator, then the entry points, then a separator
    // and the string constants.
    cgEmit('')
    int xg = 0
    while xg < CG_EXTRA.length {
        cgEmit(CG_EXTRA[xg])
        xg++
    }
    cgEmit('')
    int ff = 0
    while ff < CG_FUNCS.length {
        cgEmit(CG_FUNCS[ff])
        ff++
    }
    cgEmit('')
    int mm = 0
    while mm < CG_MAIN.length {
        cgEmit(CG_MAIN[mm])
        mm++
    }
    cgEmit('')
    int c = 0
    while c < CG_STRS.length {
        cgEmit(CG_STRS[c])
        c++
    }

    CG_IR = cgHoistAllocas(CG_IR)
}
