def require_module_features(session, uri, source, math_uri):
    document_links = require_success(
        session.request("textDocument/documentLink", {"textDocument": text_document(uri)}),
        "textDocument/documentLink",
    )
    using_line = position_of(source, "using Math::multiply")["line"]
    math_link = next(
        (
            link
            for link in document_links
            if link.get("target") == math_uri
            and link.get("range", {}).get("start", {}).get("line") == using_line
        ),
        None,
    )
    if math_link is None:
        raise RuntimeError(f"unexpected document links: {document_links}")
    if text_for_range(source, math_link.get("range", {})) != "Math":
        raise RuntimeError(f"document link targeted wrong text: {math_link}")
    if "originUri" not in math_link.get("data", {}):
        raise RuntimeError(f"document link omitted origin URI: {math_link}")
    resolved_link = require_success(
        session.request("documentLink/resolve", math_link),
        "documentLink/resolve",
    )
    if resolved_link.get("target") != math_uri or "Math" not in resolved_link.get("tooltip", ""):
        raise RuntimeError(f"unexpected resolved document link: {resolved_link}")
    tampered_link = dict(math_link)
    tampered_link.pop("target", None)
    tampered_link.pop("tooltip", None)
    tampered_link["data"] = dict(math_link["data"])
    tampered_link["data"]["targetUri"] = math_uri.replace(
        "Main.uv",
        "MissingModule.uv",
    )
    tampered_resolved_link = require_success(
        session.request("documentLink/resolve", tampered_link),
        "documentLink/resolve tampered target",
    )
    if "target" in tampered_resolved_link or "tooltip" in tampered_resolved_link:
        raise RuntimeError(f"document link resolve accepted stale data: {tampered_resolved_link}")

    module_position = position_of(source, "Math::multiply")
    module_hover = require_success(
        session.request(
            "textDocument/hover",
            {"textDocument": text_document(uri), "position": module_position},
        ),
        "textDocument/hover",
    )
    hover_text = module_hover.get("contents", {}).get("value", "")
    if "module LspProtocolFixture::Math" not in hover_text or math_uri not in hover_text:
        raise RuntimeError(f"module hover missed resolved file: {module_hover}")
    if text_for_range(source, module_hover.get("range", {})) != "Math":
        raise RuntimeError(f"module hover targeted wrong text: {module_hover}")

    for method in ["textDocument/declaration", "textDocument/definition"]:
        result = require_success(
            session.request(
                method,
                {"textDocument": text_document(uri), "position": module_position},
            ),
            method,
        )
        link = require_single_location_link(result, method)
        if link.get("targetUri") != math_uri:
            raise RuntimeError(f"{method} did not target Math file: {result}")
        if method.endswith("declaration"):
            if range_start_line(link.get("originSelectionRange", {})) != using_line:
                raise RuntimeError(f"module declaration omitted origin: {result}")
        elif range_start_line(link.get("targetSelectionRange", {})) != 0:
            raise RuntimeError(f"module definition did not target file root: {result}")

    module_end_position = position_of(source, "Math::multiply", len("Math"))
    for method in ["textDocument/declaration", "textDocument/definition"]:
        end_result = require_success(
            session.request(
                method,
                {"textDocument": text_document(uri), "position": module_end_position},
            ),
            method,
        )
        if end_result is not None:
            raise RuntimeError(f"{method} included module path range end: {end_result}")

    module_completion = require_success(
        session.request(
            "textDocument/completion",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, "using Math::multiply", len("using Ma")),
            },
        ),
        "textDocument/completion",
    )
    math_completion = next(
        (
            item
            for item in module_completion.get("items", [])
            if item.get("label") == "Math"
            and item.get("detail") == "module LspProtocolFixture::Math"
        ),
        None,
    )
    if math_completion is None or math_completion.get("kind") != 9:
        raise RuntimeError(f"module completion omitted Math: {module_completion}")
    math_edit = math_completion.get("textEdit", {})
    if text_for_range(source, math_edit.get("range", {})) != "Math":
        raise RuntimeError(f"module completion had wrong range: {math_completion}")

    require_using_completion(
        session,
        uri,
        source,
        "using Math::multiply",
        len("using Math::mul"),
        "multiply",
    )
    require_using_completion(
        session,
        uri,
        source,
        "using Math::{divide}",
        len("using Math::{di"),
        "divide",
    )


def require_using_completion(session, uri, source, anchor, offset, label):
    completion = require_success(
        session.request(
            "textDocument/completion",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, anchor, offset),
            },
        ),
        "textDocument/completion",
    )
    item = next(
        (
            candidate
            for candidate in completion.get("items", [])
            if candidate.get("label") == label
            and candidate.get("sortText", "").startswith("0:")
            and candidate.get("data")
        ),
        None,
    )
    if item is None:
        raise RuntimeError(f"using completion omitted {label}: {completion}")
    if item.get("insertTextFormat") == 2:
        raise RuntimeError(f"using completion used a snippet: {item}")
    edit = item.get("textEdit", {})
    if text_for_range(source, edit.get("range", {})) != label:
        raise RuntimeError(f"using completion had wrong range: {item}")
    if edit.get("newText") != label:
        raise RuntimeError(f"using completion had wrong text: {item}")


def require_completion_and_outgoing_call_features(session, uri, source):
    prepared_use_add = require_success(
        session.request(
            "textDocument/prepareCallHierarchy",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, "useAdd"),
            },
        ),
        "textDocument/prepareCallHierarchy",
    )
    if not prepared_use_add or prepared_use_add[0].get("name") != "useAdd":
        raise RuntimeError(f"unexpected useAdd call hierarchy: {prepared_use_add}")
    outgoing = require_success(
        session.request("callHierarchy/outgoingCalls", {"item": prepared_use_add[0]}),
        "callHierarchy/outgoingCalls",
    )
    if "add" not in {call.get("to", {}).get("name") for call in outgoing}:
        raise RuntimeError(f"unexpected outgoing calls: {outgoing}")
    if not all(call.get("fromRanges") for call in outgoing):
        raise RuntimeError(f"outgoing calls omitted source ranges: {outgoing}")
    tampered_use_add = dict(prepared_use_add[0])
    tampered_use_add["data"] = dict(prepared_use_add[0]["data"])
    tampered_use_add["data"]["uri"] = uri.replace("Main.uv", "MissingOutgoing.uv")
    tampered_outgoing = require_success(
        session.request("callHierarchy/outgoingCalls", {"item": tampered_use_add}),
        "callHierarchy/outgoingCalls tampered origin",
    )
    if tampered_outgoing:
        raise RuntimeError(f"outgoing calls accepted stale origin: {tampered_outgoing}")

    completion = require_success(
        session.request(
            "textDocument/completion",
            {
                "textDocument": text_document(uri),
                "position": position_of(source, "return result", len("return res")),
            },
        ),
        "textDocument/completion",
    )
    items = completion.get("items", [])
    labels = {item.get("label") for item in items}
    if "procedure" not in labels or "add" not in labels or "result" not in labels:
        raise RuntimeError(f"unexpected completion items: {completion}")
    add_item = next(item for item in items if item.get("label") == "add" and item.get("data"))
    result_item = next(item for item in items if item.get("label") == "result" and item.get("data"))
    keyword_item = next(item for item in items if item.get("label") == "procedure")
    if add_item.get("insertTextFormat") != 2:
        raise RuntimeError(f"callable completion did not use snippets: {add_item}")
    if add_item.get("insertText") != "add(${1:left}, ${2:right})$0":
        raise RuntimeError(f"unexpected callable insert text: {add_item}")
    expected_range = range_key(
        range_of(
            source,
            "return result",
            replacement_length=len("result"),
            add=len("return "),
        )
    )
    for item in [add_item, result_item]:
        if range_key(item.get("textEdit", {}).get("range", {})) != expected_range:
            raise RuntimeError(f"completion had wrong edit range: {item}")
    if not result_item.get("preselect"):
        raise RuntimeError(f"active local completion was not preselected: {result_item}")
    if not (result_item["sortText"] < add_item["sortText"] < keyword_item["sortText"]):
        raise RuntimeError(f"completion sort order was wrong: {completion}")

    invalid_completion = require_success(
        session.request(
            "textDocument/completion",
            {
                "textDocument": text_document(uri),
                "position": {"line": 999, "character": 0},
            },
        ),
        "textDocument/completion",
    )
    if invalid_completion.get("items") != []:
        raise RuntimeError(f"invalid position returned completions: {invalid_completion}")

    missing_position_completion = require_success(
        session.request(
            "textDocument/completion",
            {"textDocument": text_document(uri)},
        ),
        "textDocument/completion",
    )
    if missing_position_completion.get("items") != []:
        raise RuntimeError(
            f"missing position returned completions: {missing_position_completion}"
        )

    resolved = require_success(
        session.request("completionItem/resolve", add_item),
        "completionItem/resolve",
    )
    if "add(" not in resolved.get("detail", ""):
        raise RuntimeError(f"unexpected resolved completion detail: {resolved}")
    docs = resolved.get("documentation", {}).get("value", "")
    if "Adds two fixture values." not in docs:
        raise RuntimeError(f"unexpected resolved completion docs: {resolved}")

    tampered_completion = dict(add_item)
    tampered_completion.pop("detail", None)
    tampered_completion.pop("documentation", None)
    tampered_completion["data"] = dict(add_item["data"])
    tampered_completion["data"]["uri"] = uri.replace("Main.uv", "Missing.uv")
    tampered_resolved = require_success(
        session.request("completionItem/resolve", tampered_completion),
        "completionItem/resolve",
    )
    if "detail" in tampered_resolved or "documentation" in tampered_resolved:
        raise RuntimeError(f"completion resolve accepted stale URI: {tampered_resolved}")
