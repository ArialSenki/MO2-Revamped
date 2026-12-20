// MO2 Revamped: lets a test reach a private member of a class whose source is compiled on
// its own (not shipped), where "#define private public" would change the names the linker
// looks for. An explicit instantiation may name any member:
//
//   struct Layout { using type = void (Window::*)(); friend type reach(Layout); };
//   template struct Reach<Layout, &Window::buildLayout>;
//   (window.*reach(Layout{}))();
#pragma once

template <class Tag, typename Tag::type Member>
struct Reach
{
  friend typename Tag::type reach(Tag) { return Member; }
};
