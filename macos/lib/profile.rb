# frozen_string_literal: true

require 'json'
require 'digest'
require 'yaml'
require 'tempfile'
require 'fileutils'

# Keep the user's mapping in place and let Rime merge the managed overrides.
class Profile
  BASE = 'endfield_user_patch'
  START = "# >>> EndfieldIME\n"
  FINISH = "# <<< EndfieldIME\n"
  THEME = 'endfield.yaml'
  FILES = [THEME, 'squirrel.custom.yaml', 'default.custom.yaml', 'rime_ice.custom.yaml'].freeze

  def initialize(dir, storage)
    @dir, @storage = dir, storage
    @index = File.join(storage, 'active.json')
    @state = File.file?(@index) ? JSON.parse(File.read(@index)) : {}
    if settings
      id = @state.fetch('id')
      raise '备份路径无效' unless id.match?(/\Afirst(?:-[a-zA-Z0-9-]+)?\z/)
      @first = File.join(storage, id)
      raise '未找到首次备份，未修改配置' unless File.directory?(@first)
    end
  end

  def settings
    @state['settings']
  end

  def read(name)
    raise '未知配置文件' unless FILES.include?(name)
    path = File.join(@dir, name)
    raise "请手动处理链接或特殊文件 #{path}" if File.symlink?(path) || (File.exist?(path) && !File.file?(path))
    File.read(path) if File.exist?(path)
  end

  def rename_key(text, old, replacement)
    docs = YAML.parse_stream(text).children
    return [text, nil] if docs.empty?
    root = docs.first.root
    unless docs.size == 1 && root.is_a?(Psych::Nodes::Mapping) && root.style == Psych::Nodes::Mapping::BLOCK
      raise '仅支持单文档块式 YAML 根节点，请先转换格式'
    end
    keys = root.children.each_slice(2).map(&:first)
    raise '已有同名区块，请先检查配置' if keys.any? { |k| k.value == (old == BASE ? 'patch' : BASE) }
    found = keys.select { |k| k.value == old }
    return [text, nil] if found.empty?
    key = found.first
    raise '不支持重复或多行补丁键' unless found.size == 1 && key.start_line == key.end_line
    lines = text.lines
    range = key.start_column...key.end_column
    token = lines[key.start_line][range]
    lines[key.start_line][range] = replacement
    [lines.join, token]
  end

  def overlay(text, entries)
    raise '发现未接管的 EndfieldIME 区块' if text.include?(START) || text.include?(FINISH)
    raise '请先移除 YAML 文档结束标记 ...' if text.match?(/^\.\.\.\s*(?:#.*)?$/)
    base, token = rename_key(text, 'patch', BASE)
    block = START + "patch:\n"
    block << "  __include: #{BASE}\n" if token
    entries.each { |key, value| block << "  #{key.inspect}: #{value}\n" }
    block << FINISH
    newline = !base.empty? && !base.end_with?("\n")
    output = base + (newline ? "\n" : '') + block
    YAML.safe_load(output)
    [output, { 'key' => token, 'newline' => newline, 'hash' => Digest::SHA256.hexdigest(block) }]
  end

  def original(name, data)
    record = @state.fetch('files', {})[name]
    return data unless record
    return nil if name == 'rime_ice.custom.yaml' && data.nil? && !record['existed']
    if name == THEME
      raise '主题文件已被外部修改，未覆盖' unless data && Digest::SHA256.hexdigest(data) == record['hash']
      if record['saved']
        source = File.read(File.join(@first, THEME))
        raise '原主题备份校验失败' unless Digest::SHA256.hexdigest(source) == record['saved']
        return source
      end
      return record['existed'] ? data : nil
    end
    before, start, rest = data.to_s.partition(START)
    content, finish, after = rest.partition(FINISH)
    unless Digest::SHA256.hexdigest(start + content + finish) == record['hash']
      raise "#{name} 的托管区已改变，请先核对，未覆盖"
    end
    before = before.delete_suffix("\n") if record['newline'] && after.empty?
    result = before + after
    if record['key']
      result, found = rename_key(result, BASE, record['key'])
      raise "#{name} 缺少原补丁" unless found
    end
    result unless result.empty? && !record['existed']
  end

  def write(path, data)
    return File.delete(path) if data.nil?
    Tempfile.create('.endfield', File.dirname(path)) do |f|
      f.write(data)
      f.flush
      f.fsync
      f.close
      raise '写入校验失败' unless File.read(f.path) == data
      File.rename(f.path, path)
    end
  end

  # A generation's first record survives upgrades and uninstall. Only the
  # temporary transaction needs whole copies of files being written.
  def apply(settings, changes)
    FileUtils.mkdir_p(@dir)
    FileUtils.mkdir_p(@storage, mode: 0700)
    File.open(File.join(@storage, '.lock'), File::RDWR | File::CREAT, 0600) do |lock|
      raise '另一个窗口正在应用配置' unless lock.flock(File::LOCK_EX | File::LOCK_NB)
      current = File.file?(@index) ? JSON.parse(File.read(@index)) : {}
      raise '配置已在其他窗口更新，请重新打开' unless current == @state
      commit(settings, changes) { |step| yield(step) }
    end
  end

  private

  # Only retire known installer backups. Never remove unrelated user files.
  def stage_previous(pending, moved)
    allowed = FILES.map { |name| name + '.json' } + [THEME]
    Dir.children(@storage).each do |id|
      next unless id.match?(/\Afirst(?:-\d{8}-\d{6}-[a-zA-Z0-9-]+)?\z/)
      path = File.join(@storage, id)
      next unless File.directory?(path) && !File.symlink?(path)
      entries = Dir.children(path)
      next unless entries.include?(THEME + '.json') && (entries - allowed).empty?
      next unless entries.all? { |n| File.file?(File.join(path, n)) && !File.symlink?(File.join(path, n)) }
      next unless JSON.parse(File.read(File.join(path, THEME + '.json')))['hash'].to_s.match?(/\A[0-9a-f]{64}\z/)
      tmp = File.join(pending, id)
      File.rename(path, tmp)
      moved[path] = tmp
    end
  end

  def commit(settings, changes)
    pending = File.join(@storage, 'pending')
    raise "上次操作未完成，请检查 #{pending}" if File.exist?(pending)
    old = @state.fetch('files', {})
    records, writes, originals = {}, {}, {}
    (old.keys | changes.keys).each do |name|
      # A missing entry restores the original. A suspended feature keeps ownership.
      if changes[name] == :preserve
        records[name] = old[name] if old.key?(name)
        next
      end
      current = read(name)
      base = original(name, current)
      target = base
      if changes.key?(name)
        if name == THEME
          target = changes.fetch(name)
          saved = base && base != target
          if saved && YAML.safe_load(base).dig('endfield_dark_pingfang', 'author') != 'EndfieldIME'
            raise '已有其他 endfield.yaml，未覆盖'
          end
          records[name] = { 'hash' => Digest::SHA256.hexdigest(target), 'saved' => saved ? Digest::SHA256.hexdigest(base) : nil }
        else
          target, records[name] = overlay(base.to_s, changes.fetch(name))
        end
        records[name]['existed'] = !base.nil?
      end
      next if current == target
      originals[name] = current
      writes[name] = target
    end
    return puts('设置没有变化。') if writes.empty? && settings == self.settings && yield(:check)
    Dir.mkdir(pending, 0700)
    written = []
    cleanup = false
    moved = {}
    created = false
    begin
      unless self.settings
        stage_previous(pending, moved)
        @first = File.join(@storage, 'first')
        Dir.mkdir(@first, 0700)
        created = true
      end
      records.each do |name, record|
        path = File.join(@first, name + '.json')
        write(path, JSON.generate(record)) unless File.exist?(path)
      end
      if records.dig(THEME, 'saved') && !File.exist?(File.join(@first, THEME))
        write(File.join(@first, THEME), original(THEME, read(THEME)))
      end
      state = { 'id' => File.basename(@first), 'files' => records, 'settings' => settings }
      write(File.join(pending, 'restore.json'), JSON.generate(originals))
      writes.each do |name, data|
        raise "#{name} 已发生变化" unless read(name) == originals[name]
        write(File.join(@dir, name), data)
        written << name
      end
      yield(:deploy)
      write(@index, settings && JSON.pretty_generate(state))
      cleanup = true
    rescue StandardError, Interrupt
      written.reverse_each { |name| write(File.join(@dir, name), originals[name]) }
      FileUtils.remove_entry(@first) if created
      moved.each { |path, tmp| File.rename(tmp, path) }
      cleanup = true
      yield(:rollback) unless written.empty?
      raise
    ensure
      FileUtils.remove_entry(pending) if cleanup
    end
    puts '已创建初始备份。' unless self.settings
    puts(settings ? '配置已生效。' : '已恢复安装前的配置，首次备份已保留。')
  end
end
