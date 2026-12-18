#include "ui/form.h"
#include "base/layout_direction.h"

namespace gpui {

namespace component {

FieldBuilder FieldBuilder::String(Str value) {
    FieldBuilder builder;
    builder.kind = FieldBuilderKind::String;
    builder.string = value;
    return builder;
}

FieldBuilder FieldBuilder::Element(El* value) {
    FieldBuilder builder;
    builder.kind = value ? FieldBuilderKind::Element : FieldBuilderKind::None;
    builder.element = value;
    return builder;
}

Field Field::New(El* control) {
    Field result;
    result.control = control;
    return result;
}
Field& Field::Label(Str value) {
    label = FieldBuilder::String(value);
    return *this;
}
Field& Field::Label(El* value) {
    label = FieldBuilder::Element(value);
    return *this;
}
Field& Field::Description(Str value) {
    description = FieldBuilder::String(value);
    return *this;
}
Field& Field::Description(El* value) {
    description = FieldBuilder::Element(value);
    return *this;
}
Field& Field::Error(Str value) {
    error = value;
    return *this;
}
Field& Field::Required(bool value) {
    required = value;
    return *this;
}
Field& Field::Visible(bool value) {
    visible = value;
    return *this;
}
Field& Field::LabelIndent(bool value) {
    labelIndent = value;
    return *this;
}
Field& Field::Align(FieldAlign value) {
    align = value;
    return *this;
}
Field& Field::ColSpan(int value) {
    colSpan = value > 0 ? value : 1;
    return *this;
}
Field& Field::ColStart(int value) {
    colStart = value;
    return *this;
}
Field& Field::Children(El* const* elements, int count) {
    children = elements;
    childCount = count;
    return *this;
}
Field& Field::ColEnd(int value) {
    colEnd = value;
    return *this;
}

Form* Form::New(Ctx* cx) {
    Arena* a = cx->a;
    Form* f = ArenaNew<Form>(a);
    f->a = a;
    f->cx = cx;
    return f;
}
Form* Form::Child(const component::Field& field) {
    fields.Append(a, field);
    return this;
}
Form* Form::Field(Str label, El* control) {
    FormField field = {};
    field.label = FieldBuilder::String(label);
    field.control = control;
    fields.Append(a, field);
    return this;
}
Form* Form::FieldEl(El* label, El* control) {
    FormField field = {};
    field.label = FieldBuilder::Element(label);
    field.control = control;
    fields.Append(a, field);
    return this;
}

// Both apply to the field added last, the way the Rust builder chains onto
// the field it is building.
Form* Form::Required(bool v) {
    if (len(fields) > 0) {
        fields[len(fields) - 1].required = v;
    }
    return this;
}
Form* Form::Description(Str s) {
    if (len(fields) > 0) {
        fields[len(fields) - 1].description = FieldBuilder::String(s);
    }
    return this;
}
Form* Form::DescriptionEl(El* e) {
    if (len(fields) > 0) {
        fields[len(fields) - 1].description = FieldBuilder::Element(e);
    }
    return this;
}
Form* Form::SpanAll(bool v) {
    if (len(fields) > 0) {
        fields[len(fields) - 1].colSpan = v ? 0x7fff : 1;
    }
    return this;
}
Form* Form::Visible(bool v) {
    if (len(fields) > 0) {
        fields[len(fields) - 1].visible = v;
    }
    return this;
}
Form* Form::LabelIndent(bool v) {
    if (len(fields) > 0) {
        fields[len(fields) - 1].labelIndent = v;
    }
    return this;
}
Form* Form::Align(FieldAlign v) {
    if (len(fields) > 0) {
        fields[len(fields) - 1].align = v;
    }
    return this;
}
Form* Form::WithSize(UiSize v) {
    size = v;
    return this;
}
Form* Form::LabelTextSize(float px) {
    labelTextSize = px;
    return this;
}

Form* Form::Horizontal(bool v) {
    horizontal = v;
    return this;
}
Form* Form::LabelLayout(Axis axis) {
    return Horizontal(axis == Axis::Horizontal);
}
Form* Form::Columns(int c) {
    columns = c < 1 ? 1 : c;
    return this;
}
Form* Form::Footer(El* content) {
    footer = content;
    return this;
}
Form* Form::LabelWidth(float w) {
    labelWidth = w;
    return this;
}

// field.rs's FieldProps: what a Form hands each of its fields. A Field
// rendered on its own takes the defaults — vertical, Medium, a 140 px label
// column and text_sm labels.
struct FieldProps {
    UiSize size = UiSize::Medium;
    bool horizontal = false;
    float labelWidth = 140.f;
    // label_text_size. 0 keeps text_sm.
    float labelTextSize = 0;
};

// impl RenderOnce for Field.
static El* FieldRender(Ctx* cx, const Field& fld, const FieldProps& props) {
    Arena* a = cx->a;
    const Theme& th = ThemeNow(cx->app);
    // Large gaps by eight, everything else by four, and a vertical field
    // halves it between its parts.
    float fieldGap = props.size == UiSize::Large ? 8.f : 4.f;
    float inner = props.horizontal ? fieldGap : fieldGap * 0.5f;
    float labelFont = props.labelTextSize > 0 ? props.labelTextSize : 14.f;
    float lw = props.labelWidth;

    El* f = Div(a)->FlexCol()->W(kFill)->Gap(fieldGap * 0.5f);
    fld.refiner.Apply(f);

    El* head = Div(a)->W(kFill)->Gap(inner);
    if (props.horizontal) {
        head->FlexRowDir(cx->app);
        if (fld.align == FieldAlign::Start) {
            head->ItemsStart();
        } else if (fld.align == FieldAlign::End) {
            head->ItemsEnd();
        } else {
            head->ItemsCenter();
        }
    } else {
        head->FlexCol();
    }
    bool hasLabel = fld.label.IsSet() || fld.labelIndent;
    if (hasLabel) {
        El* label =
            Div(a)->FlexRowDir(cx->app)->Gap(Rems(cx, 0.25f))->ItemsCenter();
        if (props.horizontal) {
            label->W(lw);
            label->style.flexShrink = 0;
        }
        if (fld.label.kind == FieldBuilderKind::Element) {
            label->Child(fld.label.element);
        } else if (fld.label.kind == FieldBuilderKind::String) {
            label->Child(TextEl(a, fld.label.string)
                             ->Font(labelFont)
                             ->Medium()
                             ->Fg(th.foreground));
        }
        if (fld.required && fld.label.IsSet()) {
            label->Child(TextEl(a, StrL("*"))->Font(labelFont)->Fg(th.danger));
        }
        head->Child(label);
    }
    El* control = Div(a)->W(kFill)->Flex1();
    if (props.horizontal) {
        control->MinW(0);
    }
    if (fld.control) {
        control->Child(fld.control);
    }
    for (int j = 0; j < fld.childCount; j++) {
        control->Child(fld.children[j]);
    }
    head->Child(control);
    f->Child(head);

    // Rust always adds the description row, so a field without one is
    // still a half-gap taller.
    El* desc = Div(a)->FlexRowDir(cx->app)->W(kFill)->Gap(inner);
    if (fld.error.s || fld.description.IsSet()) {
        // Horizontal, the note lines up under the control.
        if (props.horizontal && hasLabel) {
            desc->Child(Div(a)->W(lw)->Shrink0());
        }
        El* note = nullptr;
        if (fld.error.s) {
            // The error takes the description's place and does not rely on
            // colour alone: a circle-x sits beside the danger text.
            note = Div(a)
                       ->FlexRowDir(cx->app)
                       ->Gap(Rems(cx, 0.25f))
                       ->Font(12)
                       ->Fg(th.danger);
            if (props.horizontal) note->MinW(0);
            note->Child(
                IconEl(a, IconName::CircleX, UiIconPx(cx, UiSize::XSmall)));
            El* text = TextEl(a, fld.error);
            if (props.horizontal) text->Wrap();
            note->Child(Div(a)->MinW(0)->Child(text));
        } else {
            note = Div(a)->Font(12)->Fg(th.mutedFg);
            if (props.horizontal) {
                note->MinW(0);
            }
            if (fld.description.kind == FieldBuilderKind::Element) {
                note->Child(fld.description.element);
            } else {
                El* text = TextEl(a, fld.description.string);
                if (props.horizontal) {
                    text->Wrap();
                }
                note->Child(text);
            }
        }
        desc->Child(note);
    }
    f->Child(desc);
    return f;
}

El* Form::IntoEl() {
    float formGap = size == UiSize::Large                               ? 12.f
                    : (size == UiSize::XSmall || size == UiSize::Small) ? 6.f
                                                                        : 8.f;
    // `field.props(ix, props)`: the form's layout, size and label column,
    // handed to every field it renders.
    FieldProps props;
    props.size = size;
    props.horizontal = horizontal;
    props.labelWidth = labelWidth > 0 ? labelWidth : 140.f;
    props.labelTextSize = labelTextSize;

    El* col = Div(a)->FlexCol()->W(kFill)->GapX(formGap * 3.f)->GapY(formGap);
    El* row = nullptr; // the row being filled, when the form has columns
    int inRow = 0;
    for (int i = 0; i < len(fields); i++) {
        const FormField& fld = fields[i];
        // visible(false): the field is left out of the form entirely.
        if (!fld.visible) {
            continue;
        }
        El* f = FieldRender(cx, fld, props);

        if (columns <= 1) {
            col->Child(f);
            continue;
        }
        // A grid of `columns` cells per row, with the wide fields on their own.
        int span = fld.colSpan < 1 ? 1 : fld.colSpan;
        if (span >= columns) {
            row = nullptr;
            inRow = 0;
            col->Child(f);
            continue;
        }
        if (row && inRow + span > columns) {
            for (int j = inRow; j < columns; j++) {
                row->Child(Div(a)->Flex1());
            }
            row = nullptr;
            inRow = 0;
        }
        if (!row) {
            row = Div(a)
                      ->FlexRowDir(cx->app)
                      ->W(kFill)
                      ->Gap(formGap * 3.f)
                      ->ItemsStart();
            col->Child(row);
            inRow = 0;
        }
        El* cell = Div(a)->Child(f);
        cell->style.flexGrow = (float)span;
        cell->style.flexBasis = 0;
        row->Child(cell);
        inRow += span;
        if (inRow >= columns) {
            row = nullptr;
        }
    }
    // Pad the last row so a lone field keeps its column width.
    if (row) {
        for (int i = inRow; i < columns; i++) {
            row->Child(Div(a)->Flex1());
        }
    }
    if (footer) {
        col->Child(Div(a)
                       ->FlexRowDir(cx->app)
                       ->W(kFill)
                       ->MinW(0)
                       ->JustifyFlexEnd()
                       ->Child(footer));
    }
    return col;
}

Form* v_form(Ctx* cx) {
    return Form::New(cx)->Horizontal(false);
}

Form* h_form(Ctx* cx) {
    return Form::New(cx)->Horizontal(true);
}

El* Field::IntoEl(Ctx* cx) const {
    El* f = FieldRender(cx, *this, FieldProps{});
    // `.when(!self.visible, |this| this.hidden())`: a Form leaves a hidden
    // field out; on its own it is still built, as display: none.
    if (!visible) {
        f->style.display = Display::None;
    }
    return f;
}

component::Field field(El* control) {
    return component::Field::New(control);
}

} // namespace component
} // namespace gpui
