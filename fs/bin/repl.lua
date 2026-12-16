-- type lua, see the result. globals are kept between lines. 'exit' quits
print("lua repl, type exit to quit")
while true do
	local line = os.input()
	if line == "exit" then
		break
	end
	-- an expression prints its value, anything else runs as a statement
	local fn, err = load("return " .. line, "repl")
	if not fn then
		fn, err = load(line, "repl")
	end
	if not fn then
		print(err)
	else
		local results = table.pack(pcall(fn))
		if not results[1] then
			print(results[2])
		elseif results.n > 1 then
			print(table.unpack(results, 2, results.n))
		end
	end
end
